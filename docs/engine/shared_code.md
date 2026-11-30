# Shared code: one place for each job

This is the list of the one file to use for each common job. Before you write a helper, find its job here and
use that file. If it does not do what you need, extend it there. Never paste its code into another file.

`scripts/dup_lint.py` checks this in CI (see [no_duplicates.md](../process/no_duplicates.md)). It fails a branch
that adds a block pasted from elsewhere, or a new copy of a helper from this table (for example the FNV-1a
constants, the CRC-32 polynomial, the Base64 alphabet, or a hand-made `Trim`). It also checks that every file named
in this table exists, except in rows marked "planned".

Paths are under `engine/include/okay/` unless they say otherwise. "Planned (dedup in progress)" means the shared
file does not exist yet: other agents are merging the copies into it. Until it lands, use the file named as
"for now", and do not add another copy.

## Before you write a helper

1. Search this table, then the [code index](code_index.md) (every public class and function, generated), then the
   code: `python3 scripts/find_existing.py <words>` searches all three and lists names close to yours.
2. Found it: call it. It does nearly what you need: extend the shared one (add a parameter or an overload) in the
   same PR, and update this table.
3. Not found: write it once, in the right shared file (`Core/`, `Math/`, ...), add a row here, and use it from every
   place that needs it.
4. Never paste a block from another file, not even "for now". If a copy is really needed (a file format table that
   must match a spec, a test that must not depend on the code it tests), mark the line with
   `dup-allow: <reason>` and explain it in the PR.
5. When you claim work on issue #422, add an `Existing:` line that names the code you build on.

## The table

| Job | Use this file | Names | Example |
|---|---|---|---|
| A download queue: files from URLs on worker threads, at most N at once, pause / resume / cancel, progress, speed and time left | `shared/DownloadQueue.hpp` (moved out of `launcher/main.cpp`; the launcher's Downloads page and OkayConsole's Store) | `okaydl::Queue` (`Add`, `Pump`, `Pause`, `Resume`, `Cancel`, `Remove`, `Items`), `okaydl::View`, `TimeLeftText`, `HumanBytes`, `FileNameFromUrl`, `ExtractZip` | `int id = q.Add(url, title, "game", author, itemId); q.Pump(nowSec);` |
| A lock on a file that works across programs, and a read-modify-write of a file under it (no lost update) | `shared/FileLock.hpp` (moved out of OkayInstaller; the launcher, OkayConsole and OkayInstaller) | `okayfile::FileLock` (`TryAcquire`, `Acquire(file, timeoutMs)`), `okayfile::RewriteLocked`, `ReplaceFile`, `ReadAll` | `okayfile::RewriteLocked(cfg, [&](std::string& text) { text = Merge(text); return true; });` |
| One copy of a program, and asking the running copy of the launcher or OkayConsole for something (come forward, open a page) | `shared/ProgramLink.hpp` (moved out of `launcher/main.cpp` and `launcher/VersionsManager.cpp`) | `okaylink::Instance::Hold`, `IsRunning`, `Ask`, `TakeNotes`, `DecideConsoleOpen`, `DecideLeave`, `SharedDataFolder` | `if (!single.Hold(okaylink::Program::Console)) { okaylink::Ask(okaylink::Program::Console, "show", "", now); return 0; }` |
| The launcher's release notes (news.cfg) and news cards made from them | `shared/NewsFeed.hpp` (moved out of `launcher/NewsHistory.cpp`) | `okaynews::ParseHistory`, `HistoryText`, `ReadHistory`, `Cards` | `for (const okaynews::Card& c : okaynews::Cards(okaynews::ReadHistory(dir / "news.cfg"), 3)) Show(c);` |
| Which chat messages were read (per conversation and group), kept in a file both programs merge | `shared/ChatSeen.hpp` (moved out of `launcher/main.cpp`) | `okaychat::ReadSeen`, `WriteSeen`, `MergeSeen`, `SeenFile`, `SafeUserFileName` | `okaychat::MergeSeen(mine, okaychat::ReadSeen(okaychat::SeenFile(dir, user)));` |
| An on-screen keyboard: the key rows, and one moved over with a controller | `shared/OnScreenKeyboard.hpp` (the editor's phone keyboard rows and OkayConsole's pad keyboard) | `okaykb::KeyRowChars`, `okaykb::PadKeyboard` (`Open`, `Step`, `Press`, `Type`, `Backspace`), `LayoutPadKeyboard` | `if (kb.Step(in) == okaykb::PadResult::Accepted) Send(kb.Text());` |
| Record a play or add playtime in the launcher's files from another program | `shared/GameLibrary.hpp` | `okaygames::RecordPlay`, `RecordPlayInFile`, `MergeHistory`, `CreditPlaytime`, `PlaytimeKeyFor` | `okaygames::RecordPlayInFile(dir / "launcher.cfg", scene, time(nullptr));` |
| A URL safe to hand to the shell or the browser | `launcher/NetGuard.hpp` | `okay::netguard::ShellSafeUrl` | `if (!okay::netguard::ShellSafeUrl(url)) return;` |
| A notification list with read / unread and cleared marks that survive a restart (the bell) | `shared/NotificationFeed.hpp` (moved out of `launcher/main.cpp`; the launcher's bell and OkayConsole) | `okay::feed::Feed` (`Upsert`, `Remove`, `MarkRead`, `Clear`, `Unread`, `Save`, `Load`), `okay::feed::Item` | `if (feed.Upsert(key, title, body, okay::feed::Download, -1, ticks, unixTime)) ShowToast();` |
| A button that means one thing on a tap and another when held (fires each once per press) | `Input/TapHold.hpp` (header only; the vehicle enter key `EnterHold` and OkayConsole's escape holds) | `okay::TapHold` (`Update`, `Progress`, `Reset`) | `if (h.Update(down, dt, 3.0f) == okay::TapHold::Hold) ReturnToDesktop();` |
| A pull-model audio output device (the OS audio thread asks for frames) | `Platform/PullAudio.hpp` (lock-free ring, S16 / F32, channel and rate conversion; Xbox WASAPI and iOS RemoteIO hosts) | `platform::PullAudioDevice`, `platform::PullAudioHost`, `platform::ByteRing` | `dev->Render(out, frames);  // from the render callback` |
| A backend whose one window belongs to the system (full screen, no OpenGL) | `Platform/SystemWindow.hpp` (Xbox UWP and iOS backends; the Android window) | `platform::SystemWindow`, `platform::SystemBackend`, `platform::MonotonicClock` | `class MyWindow : public platform::SystemWindow { ... };` |
| JSON read | `Core/Json.hpp` (RFC 8259, strict, nesting and size capped; `Limits::keepNumberText` keeps a number's text as written). Also read with it: the localization table's JSON import (`engine/src/Core/LocTable.cpp`) and the build manifest (`engine/src/Core/BuildPipeline.cpp`), whose private readers were deleted on 2026-11-29 | `okay::json::Parse`, `json::Value` (`Get`, `array`) | `json::Value v; std::string why; if (!json::Parse(text, v, &why)) ...` |
| JSON escape and write | `okay::json::Escape` in `engine/include/okay/Core/Json.hpp` (RFC 8259: every control character as `\u00xx`; `okay::json::Quoted(s)` returns the same text as a new string), and for a whole `json::Value` `okay::json::Write` / `WriteNumber` with the builders `Value::Obj()`, `Str`, `Num`, `Set`, `Push` (first user: the automation API, `okay/Automation`); the account service's `detail::JsonEscape` (`Platform/Account/AccountDetail.hpp`) is it without the quotes. Still to move onto it: `okayscript::detail::JsonEscape` in `okayscript/include/okayscript/CoreBuiltins.hpp` and the community headers' own `JStr` | `JsonEscape(s, out)` | `JsonEscape(name, out);  // appends "name" with quotes and escapes` |
| Online service request (headers, sending, test recording) | `engine/include/okay/Backend/Supabase.hpp` (`MakeRequest`), `engine/include/okay/Backend/Transport.hpp` (OkayBackend) | `okay::backend::supabase::MakeRequest`, `okay::backend::Transport`, `RecordingTransport` | `t.Send(supabase::MakeRequest(key, "GET", url, {}, token));` |
| Table rows and database functions (PostgREST query text: select, filters, order, limit, insert / upsert / update / delete, RPC) | `engine/include/okay/Backend/Database.hpp` (OkayBackend) | `okay::backend::Database`, `Query`, `AccountService::Db()` / `DbAnon()` | `svc.Db().From("cloud_saves").Select("data").Eq("key", k).Get();` |
| Read a claim from a JSON web token (no signature check) | `engine/include/okay/Backend/Auth.hpp` | `okay::backend::TokenClaim` | `TokenClaim(jwt, "sub")` |
| Base64 | `Core/Base64.hpp` (RFC 4648; `Render/Gltf.hpp`'s `Base64Decode` calls it) | `okay::base64::Encode`, `DecodeLenient`, `DecodePadded`, `DecodeUnpadded`, `Alphabet::Url` | `std::vector<std::uint8_t> bytes; base64::DecodeLenient(text, bytes);` |
| FNV-1a string hash | `Core/StringId.hpp` | `okay::StringId::HashOf`, `StringId::Make` | `constexpr auto h = StringId::HashOf("player");` |
| SHA-256, HMAC, PBKDF2 | `Crypto/Sha256.hpp` | `okay::crypto::Sha256Hash`, `Sha256`, `HmacSha256Mac`, `Pbkdf2HmacSha256` | `std::uint8_t d[32]; crypto::Sha256Hash(d, data, n);` |
| SHA-512 | `Crypto/Crypto.hpp` | `okay::crypto::Sha512Hash`, `Sha512` | `std::uint8_t d[64]; crypto::Sha512Hash(d, data, n);` |
| A file write that survives a crash or power cut (temporary file, fsync, rename, fsync the folder; a journal, an install record) | `installer/core/include/okayinstall/Durable.hpp` (paths in this row are from the repository root; library `okayinstall_core`). `okay::account::detail::WriteFileAtomic` renames without fsync: enough for settings, not for a journal | `okayinstall::WriteDurable`, `MoveDurable`, `RemoveTempLeftovers` | `std::string err; if (!WriteDurable(path, text, err)) ...` |
| A shipped file's size and SHA-256 against a list, safe relative paths in a file list | `shared/OfficialGame.hpp` (the updater's; OkayAntiCheat's signed manifest, `okay/AntiCheat/AntiCheatIntegrity.hpp`, uses it) | `okayofficial::Verify`, `FileSha256`, `SafeRelPath` | `if (!okayofficial::SafeRelPath(rel, &why)) return false;` |
| CRC-32, Adler-32 | `Core/ImageWrite.hpp` | `okay::ImageWrite::Crc32`, `ImageWrite::Adler32` | `auto c = ImageWrite::Crc32(p, n);  // pass c back in to continue` |
| Inflate (zlib, gzip, raw DEFLATE) | `Core/Inflate.hpp` | `okay::inflate::Zlib`, `inflate::Gzip`, `inflate::Raw` | `inflate::Zlib(in, n, out, {}, why);` |
| Brotli decoder (RFC 7932; library `okay_brotli`) | `Core/Brotli.hpp` | `okay::brotli::Decode` | `brotli::Decode(in, n, out, opts, why);` |
| Deflate (compress) | `Core/ImageWrite.hpp` | `ImageWrite::Deflate`, `ImageWrite::ZlibCompress` | `auto z = ImageWrite::ZlibCompress(p, n);` |
| Zip writing and listing | `Core/BuildPipeline.hpp` | `okay::buildpipe::WriteZip`, `buildpipe::ReadZipDirectory` | `buildpipe::WriteZip("out.zip", folder, true);` |
| Zip reading (inside the engine) | `engine/src/Render/ZipLite.hpp` | `Archive::Open`, `Archive::Extract` | `Archive a; a.Open(bytes); a.Extract(0, text);` |
| Write a picture stored inside a model file (FBX, glTF) where the renderer can load it | `Render/ModelImport.hpp` | `okay::WriteEmbeddedImage` (per-user cache, never next to the model) | `auto p = WriteEmbeddedImage(model, 0, ".png", bytes, n);` |
| Frame an object for a small 3D picture (thumbnail, preview camera) | `editor/PreviewFraming.hpp` | `oked::FrameObject`, `FramePivots`, `FramedNearClip` | `const oked::Framing f = oked::FrameObject(root);` |
| PNG writing | `Core/ImageWrite.hpp` | `ImageWrite::WritePNG`, `ImageWrite::EncodePNG` | `ImageWrite::WritePNG("shot.png", w, h, 4, rgba);` |
| BMP writing | `Platform/BmpWriter.hpp` | `okay::platform::WriteBmp32`, `WriteBmp32Bgra` | `platform::WriteBmp32("shot.bmp", rgba, w, h);` |
| Network tests: a script's or graph's variable, an overlay line | `tests/net_test_util.hpp` | `nettest::ScriptVar`, `nettest::GraphVar`, `nettest::HasLine` | `CHECK(nettest::ScriptVar(go, "code") == "K7Q29X");` |
| One slow call off the editor's frame (network, a whole-project read), its result taken in a later frame | `editor/WorkerCall.hpp` (threads through `shared/OkayThreads.hpp`, CLAUDE.md 21a) | `oked::WorkerCall` (`Start`, `Collect`, `Busy`, `Drop`) | `call.Start([out]{ *out = updater::CheckLatest(); }, "okay-update-check"); ... if (call.Collect()) Use(*out);` |
| A program that is one OkayUI app over its whole window (backend, window, painter, frame loop, title, the end order) | `shared/OkayUIFrameLoop.hpp` | `okayuihost::platform::RunProgram`, `ProgramDesc`, `ProgramHooks` | `hooks.frame = [&](float w, float h) { app->Frame(0, 0, w, h); }; return RunProgram(desc, hooks);  // browser/, scripteditor/, visualscript/` |
| A whole OkayUI app in an editor window of its own | `editor/OkayPanels.hpp` | `oked::DrawAppWindowOkayUI` | `DrawAppWindowOkayUI("Script Editor (Files)", &open, "##id", [&](float x, float y, float w, float h) { app.Frame(x, y, w, h); });` |
| A Visual Script graph edit (undo by gesture, wiring two plugs with the refusals, adding a picked block, a comment frame, the converter offer, an IDE command) | `editor/VisualScriptModel.hpp`, `editor/VsIdeModel.hpp` | `vsed::VsUndo`, `VsRedo`, `VsTrackUndo`, `VsTryWire`, `VsAddFromPalette`, `VsCommentAround`, `VsAcceptConvertOffer`, `VsRunCommand` | `vsed::VsTrackUndo(st, !mouseDown);  // shared/VisualScriptApp (the Visual Script program and the editor's window)` |
| A typed okay command line: split into words (no shell), Tab completion, Up/Down history, output lines with their kinds | `tools/okay-cli/CommandInput.hpp` (the launcher's Command line page and the editor's Command Line panel) | `okaycli::SplitWords`, `Classify`, `Complete`, `History`, `OutputLog` | `okaycli::Completion c = okaycli::Complete("vc sa"); // "vc save "` |
| Run okay commands inside another program (no console, no exit), or on a worker thread with Stop | `tools/okay-cli/CommandJob.hpp` | `okaycli::RunInProcess`, `okaycli::CommandJob` (`Start`, `Poll`, `Stop`) | `auto r = okaycli::RunInProcess({"scene", "list"}, projectDir); // r.lines, r.exitCode` |
| Feed a queue-mode sound device from the game loop each frame (the player, exported and web games, the editor's Play mode) | `Audio/AudioFeed.hpp` (lead follows the frame time, 71 ms to 0.5 s) | `okay::AudioFeed` (`Pump`, `Reset`, `TargetFrames`) | `AudioMixer::SetListener(cam, right); feed.Pump(scene, *audioDev);` |
| Random numbers | `Core/Random.hpp` | `okay::Random` (`Seed`, `Value`, `Range`) | `Random r(seed); float x = r.Range(-1.0f, 1.0f);` |
| Noise (Perlin, simplex, value, Worley, fBm) | `Math/Noise.hpp` | `okay::NoiseField` (`Perlin2`, `Perlin3`, `Simplex2`, `Fbm2`) | `NoiseField n(7); float h = n.Fbm2(NoiseType::Perlin, x, z);` |
| Easing curves | `Math/Easing.hpp` | `okay::Ease`, `Easing::Evaluate`, `Easing::QuadIn` ... | `float k = Easing::Evaluate(Ease::CubicOut, t);` |
| Tweens | `Core/Tween.hpp` | `okay::TweenManager` (`To`, `ToVec3`, `Virtual`), reached with `scene.tweens()` | `scene.tweens().Virtual(0, 1, 0.5f, [&](float v){ a = v; });` |
| Timers and delayed calls | `Core/Scheduler.hpp` | `okay::Scheduler` (`Invoke`, `InvokeRepeating`, `Cancel`), reached with `scene.scheduler()` | `scene.scheduler().Invoke(2.0f, [&]{ Explode(); });` |
| Camera shake | `Components/CameraMath.hpp` | `okay::cam::CameraShaker` (`Add`, `SetHandheld`) | `shaker.Add(ShakePreset::Explosion, 1.0f);` |
| Object pools | `Scene/ObjectPool.hpp` | `okay::ObjectPool` (`Get`, `Release`) | `GameObject* b = bullets.Get(muzzle); ... bullets.Release(b);` |
| Health of any object | `Components/Damage.hpp` (body in `engine/src/Components/Damage.cpp`) | `okay::HealthOf`, `DealDamage` | `float h, m; if (HealthOf(go, h, m)) ...` |
| Typed events | `Core/EventBus.hpp` | `okay::EventBus` (`Subscribe`, `Publish`) | `bus.Subscribe<PlayerDied>(fn); bus.Publish(PlayerDied{id});` |
| Messages to ActionLists | planned one broadcast helper next to `Components/ActionList.hpp` (dedup in progress). Do not write another `FindObjectsOfType<ActionList>` + `ReceiveMessage` loop | `ActionList::ReceiveMessage` | planned |
| String helpers (Trim, split, lower case) | `Core/StringUtil.hpp` (ASCII only) | `okay::str::Trim`, `SplitTrimmed`, `SplitExact` (every piece kept, empty ones too), `LowerAscii`, `UpperAscii`, `EqualsNoCaseAscii`, `HexDigitValue`, `XmlEscape` (XML 1.0: & < > " ' as entities, forbidden control characters dropped; the Xbox and Android manifests and the iOS Info.plist. Still separate: `engine/src/Testing/TestRegistry.cpp` `XmlEscape`, which writes `?` for control characters) | `auto parts = str::SplitTrimmed("a, b,,c", ',');  // {"a", "b", "c"}` |
| Two-bone IK | `Math/TwoBoneIK.hpp` | `okay::SolveTwoBoneIK`, `SolveTwoBoneIKSoft` | `SolveTwoBoneIK(root, upper, lower, target, pole, mid, end);` |
| Swing and twist split, joint limits | `Animation/JointLimit.hpp` | `okay::TwistAbout` | `float deg; Quat twist = TwistAbout(q, axis, deg);` |
| Convex contact (GJK, EPA) | `Physics/ConvexContact.hpp` | `okay::ConvexContact`, `convex_detail::Epa` | `ConvexHit hit = ConvexContact(supportA, supportB);` |
| Engine math to the physics core and back | `Physics/Core/VecConvert.hpp` | `phys::conv::P3`, `E3`, `PQ`, `EQ` (Vec3 / Quat <-> `phys::V3` / `phys::Q`) | `using namespace phys::conv; world.SetLinearVelocity(id, P3(v));` |
| Grid A* (2D grids, tilemaps, the 3D probe grid) | `AI/GridAStar.hpp`, called through `AI/Navigation.hpp` | `okay::gridastar::Search`, `DenseStore`, `SparseStore`, `GridCell`; `Navigation::GridPath`, `Navigation::TilemapPath` | `auto path = Navigation::GridPath(walkable, w, h, 0, 0, 9, 8, true);` |
| Ray against a triangle mesh | `Physics/TriMesh.hpp` | `okay::TriMesh::Raycast`, `TriMesh::RayLocal` | `mesh.Raycast(origin, dir, 100.0f, t, normal);` |
| Quaternion to rotation matrix (any precision) | `Math/Mat4.hpp` | `okay::SetRotationFromUnitQuat`, `Mat4::Rotate` | `rc::M4 r; SetRotationFromUnitQuat(r, x, y, z, w);` |
| Model readers: affine inverse, cofactors, Quake frame vertices, triangle corners | `engine/src/Render/AffineInverse.hpp`, `engine/src/Render/ReaderCommon.hpp` | `rc::InvAffine`, `rc::Cofactors3`, `rc::ReadQuakeFrameVerts`, `rc::TriCorner` | `double c[9]; rc::Cofactors3(m, c);` |
| RHI backends: resource maps (size, back buffer, count, erase, pipeline + shader lookup) | `engine/src/Render/RHI/BackendTables.hpp` | `table::Count`, `table::TextureSize`, `table::BackBuffer`, `table::Erase`, `table::FindPipeline` | `return table::Count(m_buffers, m_textures);` |
| Tests: memory and time budget of a read (counting operator new) | `tests/alloc_budget.hpp` (one source file per test program) | `budget::Measure`, `budget::PeakReset`, `budget::PeakSince`, `g_live`, `g_peak` | `Run r = budget::Measure("big", read, kCap, kMaxSeconds);` |
| Tests: hostile-input helpers for readers | `tests/reader_hostile_common.hpp` | `hostile::Sane`, `hostile::MutateBinary`, `hostile::HasNote`, `hostile::AddCorpusSeeds` | `hostile::AddCorpusSeeds(seeds, {"TER/a.ter"});` |
| Tests: own-reader routing through the import seam | `tests/own_seam_checks.hpp` | `seam::CheckSeamMatchesDirect`, `seam::CheckFlattened`, `seam::CheckEnvSwitch`, `seam::CheckDefaultBackend`, `seam::SetEnv` | `seam::CheckFlattened(path, 2);` |
| Save games | `Core/GameSaves.hpp` and `Core/SaveFramework.hpp` | `okay::GameSaves` (`Save`, `Load`, `AutoSave`), `Saveable`, `SaveWriter`, `SaveReader`, `SaveSystem` | `GameSaves::Save(scene, "slot1");` |
| Input actions (the one input system) | `Input/ActionSet.hpp`, `Input/InputRuntime.hpp`, `Input/InputActions.hpp` | `okay::InputRuntime::Actions()` (the one table), `okay::ActionSet` (`Pressed`, `Axis`), `ActionMap`, `BindingSpec`; `InputActions` is its name-based front | `if (InputActions::Down("Jump")) ...` or `if (InputRuntime::Actions().Pressed("Jump")) ...` |
| Saved fields of a component | `Scene/PropertyRegistry.hpp` | `okay::PropertyRegistry` (`Register`, `FindByName`, `TryGetProperty`) | `PropertyRegistry::TryGetProperty(go, "Health.value", v);` |
| Anti-aliased fill of outlines (exact-area coverage, non-zero or even-odd; curves flattened) | `Graphics/CoverageRaster.hpp` (header-only, std only) | `okay::raster::Coverage` (`MoveTo`, `LineTo`, `QuadTo`, `CubicTo`, `Close`, `Finish`) | `raster::Coverage c(w, h); c.MoveTo(1, 1); c.LineTo(9, 1); c.LineTo(5, 8); c.Finish(out, w);` |
| CSS colour values (#hex, rgb(), hsl(), named, transparent) | `Core/CssColor.hpp` (header-only) | `okay::csscolor::Parse`, `csscolor::Rgba`; the browser's `browser::ParseColor` calls it | `csscolor::Rgba c; if (csscolor::Parse("rebeccapurple", c)) ...` |
| Curves and splines | `Math/Curves.hpp` | `okay::Curves` (`CubicBezier`, `CatmullRom`, `ArcLength`) | `Vec3 p = Curves::CatmullRom(p0, p1, p2, p3, t);` |
| Import settings | `Core/ImportSettings.hpp` | `okay::ImportSettings` (`Defaults`, `FromPairs`), `AssetTypeFromPath` | `auto s = ImportSettings::Defaults(AssetTypeFromPath(path));` |
| An engine function for scripts (OkayScript, C#, visual-script nodes) | `Scripting/ScriptApiRegistry.hpp`; the engine's entries are in `engine/src/Scripting/ScriptApiCore.cpp` ([guide](../scripting/script_api_registry.md)). Do not add a new one to `OkayScriptVM.cpp` or `EngineApi.cpp` | `okay::ScriptApiEntry`, `AddScriptApi`, `ScriptApis`, `ScriptApiError` | `add(Fn("time", "Time", "time", {}, T::Float, fn, "Seconds since the game started."));` |
| Tests: SQL checks on a local Postgres (skip unless `OKAY_SQL_TEST_PGHOST`, fresh database, load files, count PASS/FAIL) | `tests/scripts/sql_test_lib.sh`, `tests/sql/test_helpers.sql` (paths from the repository root; the older `test_*_sql.sh` scripts still carry their own copies) | `sqltest_begin`, `sqltest_load`, `sqltest_checks`; `t.ok`, `t.as_user`, `t.try`, `t.val` | `sqltest_begin my_sql okay_my_sqltest; sqltest_load -f "$REPO/docs/sql/x.sql"` |
| Logging | `Core/Log.hpp` | `okay::Log` (`Info`, `Warning`, `Error`), `Log::Category` | `Log::Warning("missing texture: ", path);` |
| Script-side JSON, hashing, Base64 (Python, JS, shell) | the standard library | `json.dumps`, `hashlib`, `base64`, `zlib.crc32`; `JSON.stringify`; `jq` | `json.dumps(obj)` |
| okay-ms language tests: build a program with okay-cl at /O0 /O1 /O2, run it under Wine, compare with MinGW g++ | `tools/okayms/tests/program_check.hpp` (paths in this row are from the repository root) | `okayms_test::run_both`, `ProgramRun`, `wine_exit`, `bump_alloc` | `okayms_test::run_both(kRun, tally, "name", source, 0);` |
| Fuzzy match of typed letters (Quick Open, palettes, autocomplete) | `editor/ScriptIde.hpp` (paths in this row are from the repository root) | `scriptide::FuzzyScore` (`oked::FuzzyScore` in `editor/ScriptAssist.cpp` calls it); the visual-script search keeps its own scorer `VsFuzzyScore` (`editor/VisualScriptNodeDocs.hpp`, word-aware, different weights) | `if (scriptide::FuzzyScore("plc", "PlayerController.okay") >= 0) ...` |
| Script text: find / replace with case, whole word, regex; text edits; line diff | `editor/ScriptIde.hpp` (from the repository root) | `scriptide::FindAll`, `ReplaceAll`, `FindInTexts`, `ApplyEdits`, `TextEdit`, `LineDiff` | `int n; auto t = scriptide::ReplaceAll(src, "(\\w+) = 1", "$1 = 2", {true}, &n);` |
| Commands and providers editor plugins add to a window | `editor/PluginRegistry.hpp` (from the repository root) | `pluginreg::PluginRegistry`, `Command`, `RankCommands`, `ParseShortcut`, `ScriptEditorPlugins()` | `reg.AddCommand({"id", "Title", "Category", "Ctrl+Alt+T", owner, run});` |

## Keeping this list true

- Add a row in the same PR that adds a shared helper. Change the row in the same PR that moves one.
- When a dedup lands, move the row from "planned" to the real file, and shrink the baseline:
  `python3 scripts/dup_lint.py scan --update-baseline`, then commit `scripts/dup_baseline.json`.
- `dup_lint.py check` fails when a row (not marked planned) names a file that does not exist.
- When a dedup replaces an old function, mark the old one `OKAY_DEPRECATED("use X")` (`Core/Deprecated.hpp`);
  `dup_lint.py check` then fails any branch that adds a new use of it.
