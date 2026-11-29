# Automated testing

> **What this is:** Feature map area 33. Three pieces, all in `okay::testing` (headers under `okay/Testing/`, sources in `engine/src/Testing/`, part of `okay_engine`):
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (every named header, source, test, golden file, script, workflow and doc exists; the `okay-playtest` target, `playtest_runner`, the three CI shards, `ctest -j4 --timeout 300`, the RUN_SERIAL tests and `OKAY_UPDATE_GOLDEN` match the code. The CI speed section is a dated record: its test counts (805, 1099) are from 2026-11-24; `tests/CMakeLists.txt` has 1063 `add_test` lines now (counts differ because some lines run several programs or are conditional). Validator codes were not all re-checked one by one.)

Feature map area 33. Three pieces, all in `okay::testing` (headers under
`okay/Testing/`, sources in `engine/src/Testing/`, part of `okay_engine`):

| Piece | Header | What it is for |
|---|---|---|
| Play-mode tests (33.1) | `PlayTest.hpp`, `TestRegistry.hpp` | Load a scene, run it headless for N frames, assert on what happened |
| Scene validation (33.2) | `SceneValidator.hpp` | Find missing assets, missing cameras, broken scripts, NaN transforms ... before the game ships |
| Regression helpers (33.3) | `Regression.hpp` | Golden text/binary files, a scene fingerprint, software-rendered golden images |

Nothing here is pulled in by `<Okay.hpp>`; include the header you need.

## Play-mode tests

```cpp
#include "okay/Testing/PlayTest.hpp"
#include "okay/Testing/TestRegistry.hpp"
using namespace okay;
using namespace okay::testing;

OKAY_PLAYTEST_IN(movement, player_walks_right) {
    PlayTest t;                                       // fixed 1/60 s frames
    t.LoadSceneFile("scenes/level1.okayscene");       // or LoadSceneText(...), or build t.scene() by hand
    t.KeyDown('d');                                   // hold D from now on
    t.RunFrames(30);
    OKAY_EXPECT(t.PositionOf("Player").x > 1.0f);
    OKAY_EXPECT(t.RunUntil([&] { return !t.Require("Door")->active; }, 5.0f));
}
```

### How a frame runs

`PlayTest::Step()` does what the player does every frame, in the same order:
clear last frame's typed text, feed the injected input to `Input`, tick
`InputActions`, `Time::Step(dt)`, `Scene::Update(Time::DeltaTime())`. Nothing
reads the wall clock, so a run is repeatable. The constructor also resets the
global clock (`Time::ResetForTesting()`), reseeds `Random::Shared()`
(`PlayTestOptions::randomSeed`) and puts `Input` and `Game` (pause / quit) back to
neutral; the destructor does the same. Process-wide state means **one `PlayTest`
alive at a time**.

`PlayTestOptions`:

| Field | Default | Meaning |
|---|---|---|
| `dt` | 1/60 | simulated seconds per frame |
| `timeScale` | 1 | starting time scale |
| `fixedStepPhysics` | false | false: one physics step per frame; true: the player's fixed 1/50 s steps with interpolation |
| `muteConsole` | true | captured log lines do not print while the test runs |
| `treatWarningsAsErrors` | false | warnings count like errors |
| `randomSeed` | `0xC0FFEE` | seed for `Random::Shared()` |

### The API

* **Scene**: `scene()`, `LoadSceneFile`, `LoadSceneText` (false plus `LastError()` on a bad
  document, the scene stays as it was), `AdoptScene`, `NewScene`, `LoadWarnings()`.
* **Stepping**: `Step`, `RunFrames(n)`, `RunSeconds(s)`, `RunUntil(pred, maxSeconds)`
  (checks `pred` before the first frame and after every frame; the limit is frame time,
  not scaled by the time scale), `Frame()`, `SimulatedSeconds()`, `QuitRequested()`.
  `RunFrames` / `RunUntil` stop early once the game asks to quit.
* **Time**: `SetTimeScale`, `SetPaused` (the pause-menu path).
* **Finding**: `FindObject("Name")` or `("Parent/Child")`, `FindObjects`, `FindObjectWithTag`,
  `FindComponent<T>("Name")`, `FindComponent<T>()`, `PositionOf`, and `Require(name)`, which
  fails the running test and stops it when the object is missing.
* **Input** (applied at the start of the next `Step`, like the player feeds a frame):
  `KeyDown/KeyUp/TapKey` (a char or a name such as `"space"`), `SetMoveKeys({x, y})` (WASD),
  `SetAxis` / `SetLookAxis` / `SetTrigger` / `SetGamepadButton`, `MoveMouse`, `MouseDown/Up`,
  `Click`, `Scroll`, `TypeText`, `Touch`, `ReleaseAll`. `KeyDown` makes `GetKeyDown` true on
  the first frame and `GetKey` after; `KeyUp` gives `GetKeyUp` once; `TapKey` and `Click`
  hold for exactly one frame.
* **Log**: every `Log` line is captured (`LogLines()`, `LogContains`, `CountLog`, `ClearLog`).
  An error nobody declared **fails the test**: call `ExpectError("substring", times)` for
  errors the test provokes on purpose (`times` = exactly that many, `0` = any number,
  not required). `Problems()` lists what would fail; `Finish()` reports it to the running
  test (the destructor does it for you). The previous `Log::sink` keeps receiving lines.
* **Events**: `EventRecorder<E> rec(bus)` stores every `E` published on an `EventBus`.
  `EventProbe` is a component that records the messages its object receives
  (`collision_enter:Other`, `trigger_exit:Other`, `start`, `mouse_click`, ...):
  `probe->Saw("collision_enter:Ground")`, `probe->Count("trigger_")`.

### Registry and runner

`OKAY_PLAYTEST(name) { ... }` registers into suite `playtest`;
`OKAY_PLAYTEST_IN(suite, name)` picks the suite (the JUnit class). Assertions record on
the running test: `OKAY_EXPECT(cond)`, `OKAY_EXPECT_NEAR(a, b, eps)`, `OKAY_EXPECT_EQ(a, b)`,
`OKAY_FAIL(msg)`, `OKAY_NOTE(msg)` (context shown with a failure) continue; `OKAY_REQUIRE(cond)`
stops the test; `OKAY_SKIP(reason)` ends it as skipped. An exception that escapes a test
is reported as an error.

A runner is one `main`:

```cpp
int main(int argc, char** argv) { return okay::testing::RunMain(argc, argv); }
```

This repo builds `okay-playtest` (`build/bin/`), which carries the framework's own
play-tests (`tests/playtest/selftest_playtests.cpp`). A game links its tests with
`okay::engine` the same way.

```
okay-playtest                                  run everything
okay-playtest --list                           list "suite.name" of the selected tests
okay-playtest movement                         a bare word matches as a substring
okay-playtest --filter='movement.*,ui.menu*'   * and ? are wildcards, comma separates patterns
okay-playtest --exclude=slow --fail-fast -v
okay-playtest --junit=out/playtest.xml --text=out/playtest.txt
```

Exit code: `0` all passed (skips are fine), `1` a test failed or errored, `2` bad command
line or an unwritable report, `3` the filter matched nothing (`--allow-empty` makes that 0).
Tests run sorted by suite then name, so link order does not matter. The JUnit file has one
`<testsuite>` per suite and `<failure>`, `<error>`, `<skipped>` and `<system-out>` (notes)
elements; CI systems that read JUnit show failures inline. `ctest` runs it as
`playtest_runner`.

## Scene validation

```cpp
ValidatorOptions opt;
opt.assetRoot = "assets";
ValidationReport r = SceneValidator::ValidateFile("scenes/level1.okayscene", opt);
std::cout << r.ToText();        // or r.ToJson()
if (r.HasErrors()) return 1;
```

This is the validator for CI. The scene text has a second, lighter one (`Scene::Validate`,
`SceneSerializer::Validate`); `scene_hierarchy_search.md` ("Which validator?") says when to use which. `ValidateText` and
`ValidateFile` also report `scene.duplicate_guid` and `scene.broken_parent` (the loader repairs both, so only the text shows
them); `checkLinks = false` turns that off.

`Validate(scene)`, `ValidateText(text)` and `ValidateFile(path)` never change the scene
(the last two load into a scratch scene; a document that does not load is one
`scene.load` error, skipped records become `scene.load_warning`). Relative asset paths
are looked for under `assetRoot`, then each of `searchDirs` (`ValidateFile` adds the
scene's own folder); `fileExists` replaces the file test for packed archives. `proc:`
textures and URLs are built in and always found.

| Code | Severity | Meaning |
|---|---|---|
| `asset.missing` | error | a texture, audio clip, mesh, prefab, data file or font a component names does not exist |
| `asset.prefab_missing` | warning | an instance's source prefab is gone (it still works, it just cannot Apply / Revert) |
| `scene.no_camera` | warning | no `Camera` at all |
| `scene.no_active_camera` | warning | cameras exist but none is enabled and active |
| `name.duplicate` | warning | siblings share a name, so `Find("X")` reaches only the first |
| `component.duplicate_singleton` | warning | two `EventSystem`, `DayNightCycle`, `CinemachineBrain`, `PauseMenu` or `SteamManager` |
| `io.link_broken` | warning | a Logic Source I/O link with no output name, no input, or a target that no object has |
| `script.missing_file` | error, or warning if the scene carries a copy of the source | a Script or Visual Script file path that does not exist |
| `script.empty` | warning | a script with neither source nor file |
| `script.compile` | error | the script text (or the referenced file) does not compile |
| `script.backend` | error | the script's language is not in this build |
| `ref.missing_object` | warning | a `CameraFollow`, `FollowTarget2D`, `Minimap`, `Teleporter` or `TriggerZone` names an object that is not there |
| `transform.non_finite` | error | NaN or infinity in position, rotation or scale |
| `transform.zero_scale` | warning | a scale component is exactly 0 |
| `transform.rotation_unnormalized` | warning | a rotation quaternion that is not unit length |
| `transform.extreme_position` | warning | beyond `maxCoordinate` (default 1e6) on an axis |
| `object.inactive` | info | the top of an inactive subtree (reported once, with the descendant count) |
| `object.layer_range` | warning | a layer outside 0..31 |
| `physics.rigidbody_no_collider` | warning | a `Rigidbody2D` / `Rigidbody3D` with no collider on the object |
| `volume.zero_size` | warning | a `Volume`, or a Logic Source plate or trigger zone, with a size of zero or less on an axis (docs/engine/volumes.md) |
| `volume.force_zero` | warning | a Force `Volume` with strength 0 |
| `volume.no_audio` | warning | an Ambience `Volume` with no Audio Source, or an Audio Source with no clip |
| `navobstacle.zero_size` | warning | a Nav Mesh Obstacle box with a size of zero or less on an axis, or a capsule with no radius or height (docs/gameplay/navigation.md) |
| `navobstacle.carve_no_surface` | warning | a Nav Mesh Obstacle with Carve on in a scene that has no Nav Mesh Surface |
| `navobstacle.carve_no_mesh` | warning | Carve is on but the Nav Mesh Surface has no baked mesh (nothing to cut) |
| `navobstacle.carve_every_frame` | warning | Carve Only When Stationary off with Move Threshold 0: the mesh is rebuilt every frame it moves |
| `scene.duplicate_guid` | warning | `ValidateText` / `ValidateFile`: two objects carry the same `guid` (the loader gives one a new guid) |
| `scene.broken_parent` | error | `ValidateText` / `ValidateFile`: `parent N` names an object that is not in the file (it loads as a root) |

`ValidatorOptions` has a `check*` switch per group (including `checkLinks` for the two codes above), severities for missing assets, no
camera and duplicate names, and `allowDuplicateNames`. The asset fields it follows are
the same ones `SceneSerializer::CollectAssetPaths` ships with a build (plus fonts and the
prefab source); `SceneValidator::AssetReferences(go)` lists them per object. Objects a
component generated at run time (`transient`) and destroyed objects are skipped.

`ToText()` prints a summary line and one line per issue, errors first:

```
Scene 'Level 1': 1 error, 1 warning, 0 infos
[ERROR] World/Hero: Missing texture 'textures/hero.png' (SpriteRenderer.texture) [asset.missing]
[WARNING] Wall: 3 objects are named 'Wall' at the scene root; Find("Wall") only reaches the first [name.duplicate]
```

## Regression helpers

### Golden files

```cpp
GoldenResult r = CompareTextToGolden(actualText, "tests/golden/report.txt");
GoldenResult b = CompareBinaryToGolden(bytes, "tests/golden/mesh.bin", binaryOptions);
```

Text comparison normalises line endings, trailing spaces and trailing blank lines (all
switchable), and can accept numbers that differ by `numberTolerance` (absolute) or
`relativeTolerance` (a number inside a word such as `Cube2` is text, not a number).
The result says which lines differ. Binary comparison allows a per-byte tolerance and a
count of bytes allowed beyond it, or compares little-endian `float32` values within
`floatTolerance`. `CompareText` and `CompareBinary` compare two in-memory values.

**Updating a golden on purpose**: run with `OKAY_UPDATE_GOLDEN=1` (or set `update = true`).
Every check then rewrites its golden file instead of comparing; review the diff in version
control and commit it. A missing golden is a failure with `missing = true`.

### Scene digest

`DigestScene(scene)` is one line per object (path, active, layer, tag, **world** position
/ rotation / scale rounded to `decimals` (3), component types) sorted, and a 64-bit FNV hash
of the lines. Scenes with the same objects in the same state give the same digest however
they were built; moves below the rounding step do not change it; `q` and `-q` count as one
rotation. Use it to pin behaviour:

```cpp
t.RunFrames(120);
GoldenResult r = CheckSceneGolden(t.scene(), "tests/golden/after_two_seconds.txt");
OKAY_EXPECT(r.ok); if (!r.ok) OKAY_NOTE(r.message);   // the changed lines, "- old" / "+ new"
```

`HashScene` gives just the number; `DiffDigests(a, b)` lists the changed lines.

### Golden images

```cpp
Image img;
SceneRenderOptions view; view.width = 160; view.height = 90;
RenderSceneToImage(scene, img, view);                  // software renderer, in memory
ImageCompareOptions tol; tol.channelTolerance = 6; tol.maxDifferingFraction = 0.01;
GoldenResult r = CheckImageGolden(img, "tests/golden/level1.png", tol, "out/level1_diff.png");
```

`RenderSceneToImage` draws the scene's meshes with the engine's `Raster` / `RenderMeshes`
(the reference 3D path) from the main camera (or `options.camera`) into an opaque RGBA
`Image`; pixels no mesh covers show `options.background`. It draws **MeshRenderers only**:
sprites, UI, particles, terrain overlays and the sky are painted by the player and editor, not
by this pass, so they are not part of the image. The output repeats exactly on one machine
and build; different compilers round shading slightly differently, so commit goldens with a
small tolerance (`tests/test_regression.cpp` uses 6 levels on up to 1% of pixels).

`CompareImages` reports differing pixels, the largest and mean channel difference and a
**diff image** (red where a pixel is off, brighter = further, a dimmed copy elsewhere);
`CheckImageGolden` saves it to `diffPath` when the images differ. Goldens are PNG, or binary
PPM by the `.ppm` extension (`LoadImageFile` also reads ASCII PPM).

## Tests that write files

Code under test often writes files named by what it is given (a preferences save, a creation, a save slot, a
script's file builtin) relative to the current folder or the save folder. A test that runs such code with a
dummy name ("x") and is started from the repository would leave that file in the checkout.
`tests/test_sandbox.hpp` (`okaytest::Sandbox`) is the guard: it makes a private folder under the system temp
folder, makes it both the current folder and the save folder (`Save::BaseDir`), and deletes it at the end.
It refuses to run under the source tree, and `Verify()` compares the source tree's top-level files and its
`saves` / `creations` folders with how they were at the start, so a test that still writes there fails by
name. The file-writing visual-script tests (`vs_script_coverage`, `vs_registry_effect`, `vs_node_behavior`,
`vs_playground`, `vs_gameplay`, `vs_inventory`, `vs_editor_model`) use it; `test_sandbox` tests the sandbox
itself. A new test that writes files without choosing a temp folder of its own should do the same (first line
of `main()` after `RUN_SUITE`, and `CHECK(sandbox.Verify())` at the end). The regeneration switches
(`OKAY_WRITE_COVERAGE`, `OKAY_WRITE_*` for the example scenes) write into `docs/` and `examples/` on purpose and are off by default.

## Before you push (so PRs are not red)

`bash scripts/precheck.sh` runs, in about a minute, the checks that turned most PRs red: conflict markers, a branch that
no longer merges cleanly with main, `branch_lint all` (Windows thread includes, secrets, built programs, duplicate
code), the feature map, and copies between open branches. `--build <dir>` adds a syntax check of the changed C++ files
using that build folder's `compile_commands.json`, and `--build <dir> --tests` builds what changed and runs every
test program that had to be rebuilt (required before a push, CLAUDE.md rule 6). On pull requests GitHub then runs only
branch-lint, the PR-body check and the Windows cross-compile; the full suite runs on every push to main and nightly. `bash scripts/install_hooks.sh` installs it as the pre-push hook of
the clone (all its worktrees share it), so a push with a problem stops before it reaches GitHub; `git push --no-verify`
skips it once. CLAUDE.md rule 7a.

## CI speed

(History, 2026-11-24: the numbers below are from that day.)

Why the "Build & test (Ubuntu)" job was the slowest job (about 62 minutes in run 43950229920: 10 minutes waiting for a
runner, 54 minutes build, 6.6 minutes test) and what `.github/workflows/ci.yml` does about it. **The speed-up is unverified
until a real CI run; the first run after a cache change is cold.** No job, test or lint was removed or loosened, and every job
still runs on pull requests and on main under the same name. To check it, see `docs/try_it/ci1-ci-speedup.md`.

* **Windows cross-compile (the PR check), 2026-11-24.** The MinGW toolchain comes from `scripts/ci-install-mingw.sh`: only the
  win32 thread model (the release's, rule 21a; the script fails if the compiler says otherwise), cmake and ninja from the runner
  image, the .deb files from an Actions cache keyed on the Ubuntu release (`apt-mingw-win32-<codename>-`, not the image version),
  installed with no network when the cache has them, else downloaded six at a time with retries. `release.yml` uses the same
  script (plus zip, nsis, osslsigncode; key `apt-mingw-win32-release-<codename>-`). The editor's `__DATE__ " " __TIME__` lives in
  `editor/BuildStamp.cpp`: ccache never reuses a file that uses `__TIME__`, so while it sat in `editor/main.cpp` that file (about
  5 minutes) recompiled in every CI and release build. Now only the tiny file recompiles and the stamp stays exact (no
  `CCACHE_SLOPPINESS`). The PR check prints `ccache -s` and the slowest
  build steps. `workflow_dispatch` with `pr_check_only` runs just this job on a branch.
* **The Ubuntu test job runs in three shards, 2026-11-24.** The one job took about 125 minutes, 114 of them compiling (the ~1000
  test programs plus the engine on 4 cores). Now `build-and-test` is a matrix of three jobs, "Build & test (Ubuntu 1/3)" to "3/3",
  each configured with `-DOKAY_TEST_SHARD=K/3` (`cmake/OkayTestShard.cmake`), and a small gate job keeps the old name
  "Build & test (Ubuntu)" (`needs` the three, green only if all are), so the release gate (`scripts/fast_release.py`) and the
  rules that name it still work. How a test gets its shard: an MD5 hash of the test program it runs (first word of COMMAND, or the
  first `$<TARGET_FILE:x>`), else of the test's name, modulo 3; so all the tests of one program share a shard and each program is
  compiled once. Test programs that no kept test runs are taken out of `all` (`EXCLUDE_FROM_ALL`); the engine, tools and libraries
  are always built. Each shard still compiles the whole engine, so the expected time is the engine plus a third of the tests, not
  a third of the old time. With `OKAY_TEST_SHARD` empty (the default, and every other build) nothing changes: the test list, the
  test properties and `build.ninja` were compared with main's. Each shard job runs `tests/scripts/check_test_shards.py build` after
  Configure: its tests are exactly its share of `okay_test_shard.json` (every test with its shard), and every program a test runs is
  made by `all`. Locally, `check_test_shards.py --full <unsharded> <shard1> <shard2> <shard3>` also checks every test is in exactly
  one shard (1099 tests: 367 / 366 / 366; 353 / 333 / 350 test programs). Caches: `ccache-ubuntu-ci-s<K>-<sha>`, falling back to
  `ccache-ubuntu-ci-` (the old unsharded cache), 1G each instead of one 2G. Unverified until a real run on GitHub. The tests do not
  use DEPENDS or FIXTURES; if one is added, both tests must run the same program or the check reports it.
* **Tests run four at a time:** `ctest -j4 --timeout 300`. Before this the 805 tests ran one by one. A scan of `tests/` found no
  two tests that write the same file or listen on the same port (temp folders are unique, servers use port 0, the few fixed
  ports are each used by one test). Tests that time a real operation against a tight limit are marked `RUN_SERIAL` at the end
  of `tests/CMakeLists.txt` (`physics_deep_improved` 6 ms per step, `loop_audit2`, `bughunt_round3`, `frame_pacing`,
  `platform`, `own_http_net`, `launcher_versions`, `launcher_download_own`, `native_fetch`, `playfab_own`), so ctest runs each of
  them with nothing else running. A new test with a tight timing limit should be added to that list. `--timeout 300` is only the
  default: a test with its own `TIMEOUT` property keeps it.
* **Compiler cache is saved by pushes to main only.** Each C++ job restores its ccache with `actions/cache/restore` and ends with
  a "Save compiler cache (main only)" step (`actions/cache/save`, `if: github.event_name == 'push' && github.ref == 'refs/heads/main'`).
  Before, every PR run of eight jobs saved a new cache of up to 2 GB per commit, far over GitHub's 10 GB repository limit, so caches
  were evicted and builds ran cold. A PR run now starts from main's latest cache (a PR can read the default branch's caches) and
  writes nothing. Cost: a second push to the same PR does not get the first push's objects; it gets main's. The key prefixes
  (`ccache-ubuntu-ci-`, `-player-`, `-editor-`, `-ownstack-`, `-anticheat-`, `-assimp-`, `-mingw-ci-`, `-web-`) did not change.
  The main job prints `ccache -s` at its end ("Compiler cache statistics") so the hit rate is visible. `release.yml` still saves its
  own `ccache-mingw-` cache and was not changed.
* **lld linker: tried and removed.** The first CI run of this change linked the tests with lld and 14 tests (the visual-script
  ones, `examples_work`, `play_start_bench`, `duplicate_components`, `net_anticheat_components`) aborted with an uncaught
  `std::invalid_argument: stof`, although every `std::stof` in the tree is inside a `try`/`catch (...)`. A handler that does not
  catch means unwinding broke, and the linker was the one change that touches that, so it was taken out. Not proven by a local
  rebuild (see UNFINISHED). If lld is tried again, do it in its own PR and run the whole suite.
* **Nothing built twice, nothing dropped.** The Ubuntu test job used to build the launcher (also built by the "editor" job, which
  configures `OKAY_BUILD_LAUNCHER=ON`) and the sandbox game plus `netdemo` and `physicsdemo` (built nowhere else). The launcher is now
  left to the editor job and the sandbox and examples moved to the "player" job (`-DOKAY_BUILD_SANDBOX=ON`), which runs in
  parallel. Configuring both ways gives the same 805 tests (`ctest -N` compared), so no test was lost.
* **Release safety** (`release.yml`): a first step fails the run if `v<version>` already has a GitHub release (never re-run a
  version); a `release` concurrency group queues a second release run behind the first (never cancelled); the "Make the release
  visible (latest)" job now needs the Linux server job to have **succeeded** (before: anything but cancelled, so a failed server build
  still became latest). The publish, signing, secrets and checksum steps were not touched.

### Considered and not done

* **Build tests at -O2:** the release programs are built at -O3, tests would then run different code than players get, and the
  6 ms physics timing test would get less headroom. Not worth the fidelity loss.
* **Folding the 6 Windows tests into the dist tree** (`windows-cross`): the dist tree is the release script's build (tests off, Assimp
  on, libsodium required). Turning tests on there would change the release build script. The second tree is kept.
* **Unity or shared object libraries for the tests:** changes how every test compiles; not safe without a measured CI run.
* **`paths-ignore` for docs-only PRs:** left out on purpose (it can leave required checks missing).
* Not added: ccache to the ASan job (`sanitizers`) and `own-http` jobs, which have none today.

## Tests of the testing code

`test_testing_registry`, `test_playtest`, `test_scene_validator` and `test_regression` in
`tests/`, plus the `okay-playtest` self-tests. The committed goldens are
`tests/golden/regression/cube.png` (software-rendered cube) and `mover_world.txt` (scene
digest after one second of play); refresh them with
`OKAY_UPDATE_GOLDEN=1 build/tests/test_regression` and
`OKAY_UPDATE_GOLDEN=1 build/bin/okay-playtest selftest.world`.

## Not covered yet

The editor's test-runner window, UI-widget and audio assertions, networked (multi-process)
play-tests, and golden images of what the GPU renderers draw (the helper uses the software
renderer only). A script that reads the wall clock, a thread, or a network socket makes a
play-test non-deterministic; `PlayTest` cannot prevent that.
