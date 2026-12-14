# Display settings

> **What this is:** `okay::DisplaySettings` (`okay/Core/DisplaySettings.hpp`) holds what the Settings screen changes about the window and the picture: the **window mode**, the **resolution**, **vsync** and the **quality preset**.
>
> **Status:** Reference page for this feature. Kept as written; not extended (rule 5).
>
> **Last checked:** 2026-11-29 (paths, the display helper and the backend; the rest of the text was not re-checked against the code).

`okay::DisplaySettings` (`okay/Core/DisplaySettings.hpp`) holds what the Settings screen
changes about the window and the picture: the **window mode**, the **resolution**, **vsync**
and the **quality preset**. It is plain data: nothing in it needs a window, so a settings
screen, a tool or a test can use it before a window exists. A host (the player, the editor's
Play mode) watches `DisplaySettings::Generation()`, which goes up on every change, and applies
what it finds. Tests: `display_settings`.

```cpp
DisplaySettings::SetMode(WindowMode::Borderless);   // Windowed, Borderless or Fullscreen
DisplaySettings::SetResolution(1920, 1080);         // clamped into 640x360 .. 16384x16384
DisplaySettings::SetVSync(false);
DisplaySettings::SetQuality(1);                     // 0 Low, 1 Medium, 2 High
```

Everything is saved in Prefs (`video.windowmode`, `video.width`, `video.height`, `video.vsync`,
`video.quality`, and the older `video.fullscreen`, which is 1 in both full-screen modes so
older builds still go full screen). `DisplaySettings::Save()` writes them (each Set does) and
the host writes the prefs file as it does for the other settings.

## Window modes

| `WindowMode` | Meaning | SDL flag a host used (history: SDL was removed on 2026-11-27) |
| --- | --- | --- |
| `Windowed` | a normal window of the chosen size | none |
| `Borderless` | a borderless window over the whole desktop | `SDL_WINDOW_FULLSCREEN_DESKTOP` |
| `Fullscreen` | exclusive full screen at a listed resolution | `SDL_WINDOW_FULLSCREEN` with the display mode of `EffectiveResolution()` |

`Modes()` lists the three, `ModeName(mode)` and `ParseMode(text, mode)` convert to and from
`"windowed"`, `"borderless"` and `"fullscreen"` (any case; `"window"` and `"fullscreen_desktop"`
are accepted too). `Fullscreen()` is true in both full-screen modes, and `SetFullscreen(true)`
means `Borderless` (what the older on/off switch drew: a desktop-size full screen window),
so the existing Settings screen toggle and the Alt+Enter key keep working as before.

## Resolutions

`Resolutions()` is the list a settings screen offers, sorted small to large with no repeats.
Without help it is a standard list (800x600, 1024x768, 1280x720, 1280x800, 1366x768, 1440x900,
1600x900, 1680x1050, 1920x1080, 1920x1200, 2560x1080, 2560x1440, 2560x1600, 3440x1440,
3840x2160). A host that knows the display gives it better data:

```cpp
DisplaySettings::SetDesktopResolution(dm.w, dm.h);                  // the list stops there and includes it
DisplaySettings::SetSupportedResolutions({{1280, 720}, {1920, 1080}});   // or the monitor's own mode list
```

Entries outside the allowed range and repeats are dropped; an empty list goes back to the
standard one. `SetResolutionIndex(i)` chooses from the list, `ResolutionIndex()` says where
the current size is in it (-1 when it is not listed), `NearestResolution(w, h)` finds the
listed size closest to any size, `ClampResolution(w, h)` forces a size into the allowed
range, and `ClearResolution()` goes back to the host's own default size. A size in range is
kept as given (a window may be any size); `HasResolution()` is false until one was chosen.

What a host applies is `EffectiveResolution()`:

| Mode | Result |
| --- | --- |
| Windowed | the chosen size |
| Borderless | the desktop's size when `SetDesktopResolution` was called, else the chosen size |
| Fullscreen | the listed size nearest to the chosen one (the desktop's when none is chosen) |

It is `0 x 0` when nothing is chosen and the desktop is unknown: keep the host's own size.

## Quality presets

`SetQuality(q)` (0 to 3; other numbers are clamped) applies the level to the renderer's shared
switches and bumps `Generation()`. The table, `DisplaySettings::Preset(q)` (Ultra since 2026-12-08):

| | Low | Medium | High | Ultra |
| --- | --- | --- | --- | --- |
| shadows (`ShadowsEnabled`) | off | on | on | on |
| shadow map size (`ShadowMapResolution`) | 1024 | 2048 | 4096 | 4096 |
| shadow distance (`ShadowDistance`) | 40 | 80 | 120 | 200 |
| shadow cascades (`ShadowCascades`) | 1 | 3 | 4 | 4 |
| shadow softness (`ShadowSoftness`) | 1.0 | 2.5 | 3.0 | 3.0 |
| per-pixel lighting | off | off | on | on |
| bloom, ambient occlusion | off | off | on | on |
| FXAA | off | on | on | on |

Medium is the look the renderer ships with. Shadows, the shadow map size, distance and
cascades, bloom and ambient occlusion are read by the software renderer and the GPU backends
(OpenGL and Direct3D 11 through `ShadowSetup.hpp`; Direct3D 12 reads the map size); FXAA and
per-pixel lighting only change the software path. (With Shadows on, the software renderer lights per pixel while a shadow map exists even if per-pixel lighting is off: `ShadowsUsePerPixel()`, default on.)

The preset is applied once a **level was chosen** (`QualityChosen()`: `SetQuality` was
called, a saved `video.quality` was loaded, or the automatic first-run pick was applied with `SetQualityAuto`). Until then `ApplyQuality()` does nothing, so
a game's own render settings (Build Settings: shadow distance, bloom...) are not overwritten the
first time the player toggles vsync. `ApplyPreset(q)` applies a level regardless.

**For this run only and the recommended level** (2026-11-29, [hardware_detection.md](hardware_detection.md)):
`SetQualityForThisRun(q)` applies a level at once (the player calls it for `OKAY_QUALITY=low|medium|high|auto`);
`ApplyQuality()` keeps applying it, but `Save()` keeps writing what the player saved (or nothing), and `SetQuality` or
`Load` ends it. `SetDetectedQuality(q)` records the automatic pick of `okay::hw` for this PC; it applies nothing, and
`QualityOptionLabel(q)` turns that level's name into "High (recommended)", which the Settings screen's Quality list shows.

**The automatic pick on a game's first run** (round H3, owner approval 2026-11-29, [hardware_detection.md](hardware_detection.md)):
`SetQualityAuto(q)` applies a level and saves it as `video.quality` plus `video.quality.auto=1`, meaning "the automatic
pick, not the player's choice". `QualityAuto()` says whether the saved level carries that mark, `PlayerQuality()` gives
the level the player chose (-1 when none, or when the saved one is the automatic pick). A saved `video.quality` with no
mark (every settings file from before H3) is the player's choice. `SetQuality` removes the mark; `UseAutoQuality()` is
the way back (the detected level, applied and saved with the mark). `SetAutoQualityEnabled` records whether the game
allows the pick (the player's start-up step sets it from Build Settings); only then does the Settings screen's Quality
list get a fourth row, `AutoQualityLabel()` = "Auto (High)", after Low / Medium / High (so scripts that set index 0 to 2
keep working). Opening Settings keeps a run-only level in force (it used to end it).

## Renderer features (OkayRenderer's switches)

Since 2026-12-08 each level also sets OkayRenderer's feature switches (`RendererSwitch`, `DisplaySettings::SwitchInfo`),
so the editor (View > Rendering & Performance > Graphics features, a window of its own, and the same section at the
end of the Lighting window) and a game's Settings screen (its GRAPHICS rows) can try them and turn them
on and off. One model, in `DisplaySettings`; the renderer follows it (`SceneRenderer::FollowSettings`, at the start of
the next frame after `Generation()` moves).

| Switch (key) | What people see (the tooltip has the accurate name) | Low | Medium | High | Ultra |
| --- | --- | --- | --- | --- | --- |
| `aa` | Smooth edges: Off / Quick (edge smoothing) / Multisample (MSAA) / Over time (TAA) | Over time | Over time | Over time | Over time |
| `reflections` | Reflections on shiny surfaces (SSR) | off | off | on | on |
| `volumetric_fog` | Light beams in fog (volumetric fog, compute) | off | off | on | on |
| `ao` | Shading in corners: Off / Simple (SSAO) / Detailed (GTAO) | Off | Simple | Detailed | Detailed |
| `many_lights` | Many lights at once (clustered lighting, compute) | off | on | on | on |
| `gpu_culling` | Faster shadows with many objects (GPU shadow caster culling) | on | on | on | on |
| `shadows` | Shadow quality: Off / Low / Medium / High / Ultra | Off | Medium | High | Ultra |
| `texture_memory` | Texture memory (streaming budget): 256 MB / 512 MB / 1 GB / 2 GB | 256 MB | 512 MB | 512 MB | 1 GB |
| `decals` | Decals (projected marks; `SceneRenderer::DecalBudget`, 0 off) | on | on | on | on |
| `ray_tracing` | Ray-traced shadows (sun and up to 4 lamps; compute) | off | off | off | on |
| `rt_occlusion`, `rt_reflections`, `rt_gi` | Ray-traced corner shading, ray-traced reflections, light bouncing off walls (DDGI probes); with ray-traced shadows on | off | off | off | on |
| `rt_denoise` | Steady ray-traced lighting (the temporal denoiser, `RayTracedHistory` 0.85 / 0) | off | off | off | on |
| `atmosphere` | Realistic sky (the atmosphere's precomputed tables, aerial perspective) | off | on | on | on |
| `clouds`, `cloud_shadows` | Volumetric clouds, their shadows on the ground and in the fog | off | off | on | on |
| `auto_exposure` | Automatic brightness (automatic exposure with eye adaptation; compute) | on | on | on | on |
| `bloom` | Glow around bright light (physically based bloom; off: the older glow) | on | on | on | on |
| `colour_grading` | Colour grading (the scene's 3D look-up table) | on | on | on | on |
| `depth_of_field` | Camera lens blur (depth of field from the lens with bokeh; off: the older blur by focus range) | off | on | on | on |
| `motion_blur` | Motion blur (per object, from the motion picture) | off | on | on | on |
| `film_grain` | Film grain (where the scene sets it) | on | on | on | on |
| `render_scale` | Render scale: 100 % / 85 % / 67 % / 50 % of the width and height, brought to full size by TAA | 67 % | 85 % | 100 % | 100 % |
| `sharpening` | Sharpening after the upscale (adaptive; only below 100 %) | on | on | on | on |
| `dynamic_resolution` | Hold the frame rate: Off / 30 / 60 / 120 fps (the render scale follows the frame time, 50-100 %) | Off | Off | Off | Off |
| `soft_shadows` | Shadows soften with distance (PCSS: the edge widens with the gap to the caster and the light's size) | off | on | on | on |
| `contact_shadows` | Small contact shadows (the sun's, screen-space; with Shading in corners: Detailed) | off | off | on | on |
| `shadow_cache` | Reuse still shadows (a cascade or lamp face drawn again only when something in it moved) | on | on | on | on |
| `ocean_waves` | Ocean waves on the graphics card (the FFT ocean in compute; off: its eight strongest short waves as Gerstner waves per pixel) | off | off | on | on |
| `water_refraction` | Water bends what is under it (Snell's law; the Beer-Lambert fading stays either way) | on | on | on | on |
| `water_reflections` | Reflections on water (screen-space, then the sky or a probe) | off | on | on | on |
| `water_foam` | Foam on waves and shores | on | on | on | on |
| `caustics` | Light patterns under water | off | off | on | on |
| `underwater` | Underwater view (fading and colour under the surface, a clean waterline) | on | on | on | on |
| `lens_flare` | Lens flare (ghosts and a halo of the brightest light, the sun's star while it shows; round 9, where the scene keeps it on: on in a new scene) | on | on | on | on |
| `particle_lighting` | Light and shadow on particles (round 10: smoke, dust, rain and snow take the sun's, the lamps' and the ambient light and the sun's shadow; for the effects that keep "Lit by Lights") | on | on | on | on |
| `soft_particles` | Soft particle edges (round 10: a particle fades where it meets a surface; for the effects with a "Soft Edge") | on | on | on | on |
| `seethrough_shadows` | Shadows from see-through objects (round 11: a see-through object casts a lighter shadow, coloured glass a coloured one; off: none, and glass a black one) | on | on | on | on |
| `relief` | Depth in flat surfaces (round 11: a surface with a Height Picture shows real depth, parallax occlusion mapping; off: flat) | on | on | on | on |
| `object_detail` | Detail of far objects: Low / Medium / High / Ultra (level of detail: LOD Groups keep each level 0.5 / 0.75 / 1 / 2 times as far, `visibility::LodBias`) | Low | Medium | High | Ultra |
| `lod_cross_fade` | Smooth detail changes (the LOD cross-fade: a change of level is mixed over 8 frames with a dither, `visibility::LodFadeFrames`; off: in one frame) | on | on | on | on |
| `mesh_memory` | Mesh memory (mesh streaming budget, `SceneRenderer::MeshBudgetBytes`): 256 MB / 512 MB / 1 GB / 2 GB | 256 MB | 512 MB | 512 MB | 1 GB |

The camera effects' switches allow what the scene's post settings ask for: a scene with no motion blur or film grain
(the default for a new scene; grain is an artistic choice) draws none at any level. Low smooths edges over time (TAA)
since 2026-12-08: TAA is what brings its 67 % picture back to full size; with the quick edge smoothing the render scale
does nothing. The render scale's three rows work only with Smooth edges at "Over time" (the editor greys them out
otherwise, with the reason).

**No level chosen** (a new install, the editor until a level is picked): the renderer as it ships, every feature on (rule
17), ray tracing included, with High's shadows and texture memory, each camera effect as the scene sets it, the full
render scale (100 %, sharpening as shipped) and no dynamic resolution; the editor says "(not chosen: every feature on)".
Since 2026-12-09 the editor does not start there: with no level chosen it applies this PC's automatic level for the run
(`SetQualityForThisRun`, nothing saved; "(automatic for this PC)" beside the level), because every feature at once held
the Scene view of a 450-object map under 30 frames a second (docs/rendering/okay_renderer.md, "Frame cost of a built map").
Ray tracing is on only at **Ultra** among the levels: measured with `okay-render-bench` on llvmpipe (a CPU rasteriser,
where compute work is far slower than on a graphics card; 320 x 180, 4 samples, two paired rounds, 2026-12-08) it about
halves the frame rate: simple 20-21 fps against 29-31 without, shadows 12 against 22-23, many_objects 3.1 against 6.1. That
is too much for High, which keeps the shadow maps. Unverified on a graphics card, where it may be cheap enough for High.

**One table for both lists** (2026-12-09). `DisplaySettings::SwitchRow(i)` lists every switch exactly once, in the
order the lists show them, with its group (`SwitchGroupName`: Edges and surfaces, Light and shadow, Speed and memory,
Ray tracing, Sky, Camera, Film look, Fog and particles, Resolution, Water, Surfaces; no group has more than the six
places the Settings screen shows at once, which is why the fog stands with the particles, the colour grading with the
grain, and "Many lights at once" with the speed switches)
and the switch it works with, if any (`parent`, `parentNeeds`:
`SwitchRowUsable` says whether that one allows it, with the reason). The editor's Graphics features window and the
game's Settings screen both draw from it, so a new switch cannot be in one and missing from the other; before, each
had its own hand-written list and the game's had 8 of the 36. Rounds 9 to 11 added five switches (43 now): Lens flare
under Camera, the two particle switches under Fog and particles, Shadows from see-through objects under Light and
shadow (it works with Shadow quality on), Depth in flat surfaces. Rounds 12 to 14 added six more and this work three
(49 now): Shadows from particles under Fog and particles (it works with Shadow quality on), Bounced light on screen
under Light and shadow, a group Surfaces for Depth in flat surfaces, Sharp painted ground, Pictures on cliffs (it works
with Sharp painted ground on), Soft light in skin and See-through in any order, and Mesh memory, Detail of far objects
and Smooth detail changes under Speed and memory. `display_settings` fails when a switch has no row, or
two, or no label; `ui_input_guard` fails when a row has no control or label on the Settings screen, or a label does not
fit its place.

**The game Settings screen** shows every switch, one group at a time: a list beside the GRAPHICS caption picks the
group, and the group's switches (six at most) fill three places across in two rows, so the screen still fits a
720-pixel-high window (718 pixels, as before: no row was added). A switch with two values is a switch, one with more a
list; the labels are the table's (a long one shrinks to fit its place). Two rows keep a combined meaning: "Ray tracing"
is a list (Off; Shadows: ray-traced shadows, corner shading, the denoiser; Full: also reflections and bounced light)
and "Realistic sky" sets the atmosphere, the clouds and their shadows together (`DisplaySettings::SetRayTracingLevel`,
`SetRealisticSky`); the parts have their own rows in the same group. A row the device cannot run, or whose parent
switch is off, is greyed out and its label dimmed (no tooltips in a game). A Settings screen saved with the older rows
(four lists and four switches) gets the missing rows and the new places when it opens. What the older screen did not
have: decals; soft, contact and reused shadows; GPU culling, texture and mesh memory, detail of far objects, smooth
detail changes; the ray-traced parts and the clouds and their shadows as rows of their own; the six camera effects;
render scale, sharpening, holding the frame rate; the six water switches.

A switch the player sets on
its own (`SetRendererSwitch`) is saved as `video.r.<key>` and makes the level show as "High (custom)"
(`QualityCustom`, `QualityLabel`); choosing a level again, or `ClearRendererChoices`, puts every switch back to the
level's value. Shadow quality sets the same shadow switches as the table above (Off draws none). The keys stay the same
from release to release; new switches are added at the end. A ray-traced part (or the cloud shadows) is greyed out in
the editor while ray-traced shadows (the clouds) are off.

**What the device can run.** The renderer reports it when it starts (`SetRendererSupport`): light beams in fog and
many lights, ray tracing (with its parts) and automatic brightness need compute shaders, the GPU culling also indirect
draws. A switch the
device cannot run is greyed out with the reason in its tooltip (the Settings screen dims its label), `SetRendererSwitch`
refuses any value but off with that reason, and `EffectiveRendererSwitch` gives the renderer 0 for it.

**Environment variables still win**, for tests and comparisons: `OKAY_ANTIALIAS`, `OKAY_SSR`, `OKAY_VOLUMETRIC_FOG`,
`OKAY_AO`, `OKAY_RENDERER_CLUSTERS`, `OKAY_GPU_CULLING`, `OKAY_SHADOW_QUALITY`, `OKAY_RAYTRACING`, `OKAY_RAYTRACED_GI`,
`OKAY_ATMOSPHERE`, `OKAY_CLOUDS`, `OKAY_AUTO_EXPOSURE`, `OKAY_PHYSICAL_BLOOM`, `OKAY_LUT`, `OKAY_BOKEH`,
`OKAY_MOTION_BLUR`, `OKAY_FILM_GRAIN`, `OKAY_LENS_FLARE`, `OKAY_RENDER_SCALE`, `OKAY_SHARPEN`, `OKAY_DYNAMIC_RESOLUTION`,
`OKAY_LOD_CROSS_FADE` (`EnvOverride` reads
their text; `OKAY_TEXTURE_STREAM_MB` and `OKAY_MESH_STREAM_MB` keep their exact sizes, and the render scale's three keep their exact numbers: 0.6,
a strength, a target in milliseconds, with the nearest choice shown). The
editor shows "(set for this run)" on a switch one of them sets.

**Where it is saved.** A game: Prefs, with the other `video.*` values (the Settings screen saves on Done; a change is
saved when made). The editor: its own settings file (`rquality`, `r_<key>` lines).

## Saved settings at start-up

Call `DisplaySettings::Restore()` once after `Prefs::Load`. It reads the saved values and, when
there are any, bumps `Generation()` so a host that watches it applies them on its first frame
(the player does this). Without saved values nothing changes. `Load()` alone reads the values
without bumping the generation. Bad saved values are ignored or clamped: an unknown window mode
falls back to the older `video.fullscreen` key, a size that is not two positive numbers is
dropped, a quality outside 0 to 2 is clamped.

## Hooking a host

The player reads `Generation()` each frame and applies fullscreen, vsync and quality; it now
calls `Restore()` at start. A host that wants the window mode and size applies them in the same
place.

The player and the editor do this with `shared/PlatformDisplays.hpp` (`okay::platformdisplay::ListMonitors` and
`Apply`), which goes through the `okay::platform` seam. It replaced `shared/SdlDisplays.hpp`, which called SDL
directly; SDL left the programs on 2026-11-27 and our own platform backend is the only one
(`BackendKind::Own`). `Apply` sets the windowed size, borderless desktop fullscreen, or exclusive fullscreen at a
listed mode (desktop fullscreen where the backend cannot change the video mode).

## Monitors and refresh rate

`DisplaySettings::SetMonitors` takes the list from the helper. Each monitor has a name, a
place on the desktop, the desktop size, and its modes (`width`, `height`, `refreshHz`).
Modes outside 640x360 .. 16384x16384, or with a refresh rate below 0 or above 1000, are
dropped. The rest are sorted small to large, then by rate, with exact repeats removed.

`SetMonitorIndex` / `SetMonitorName` choose one (the name matches any case). `RefreshHz` /
`SetRefreshHz` is the rate in hertz; 0 means the monitor may choose. `Resolutions()` for the
Settings screen is that monitor's sizes. `RefreshRates()` is the rates listed for the chosen size.

`ResolveSaved()` runs after the list is known. A saved monitor name that is not connected
falls back to the first monitor. A saved size that monitor does not list falls back to the
nearest listed size (the smaller one when two are equally close). A saved rate that is not
listed falls back to the nearest listed rate (the lower one on a tie). Nothing saved stays
nothing: the host keeps the size it opened with.

## Keep these settings?

Apply on the Settings screen remembers the current choice and starts a 10-second clock
(`BeginTrial`). The screen asks "Keep these settings?" and counts down. Keep
(`KeepTrial`, or Done) stores the new choice. Revert, or the clock running out
(`TickTrial`), puts the previous monitor, mode, size and rate back and the host applies
that because `Generation()` moved.

The choice is saved with `video.pending=1` and `video.prev.*` while the question is open.
If the game quits before Keep or Revert, the next launch (`Restore`) throws the unconfirmed
choice away and uses the previous one.

## The Settings screen

The shipped screen (`UITemplates::AddSettings`, driven by `SettingsScreen`) has Monitor,
Display mode (Windowed, Borderless, Fullscreen), Resolution, Refresh rate, VSync, Quality
and Apply, plus the audio and accessibility rows and Done. The four display rows wait for
Apply. VSync, quality, volume and the accessibility rows still change as you move them.
An older scene that still has a Fullscreen switch keeps working: on means borderless.

## Scripts

Text scripts, the visual-script nodes `Fn.*` (titles such as Get Monitor, Set Display Mode,
Set Refresh Rate, Begin Display Confirm) and the action-list steps read and set the same
choice. `begin_display_confirm` starts the 10-second question; `keep_display_settings` and
`revert_display_settings` answer it. `set_display_mode` takes `windowed`, `borderless` or
`fullscreen`.

The pure rules (filtering, the nearest mode, the fallback, the saved text, the clock) live
in `okay/Core/DisplayModes.hpp` and do not need a window. Tests: `display_settings`,
`display_screen`.

## What changed

- **Quality presets drive the shadows.** `ApplyQuality` only flipped shadows, per-pixel lighting,
  bloom, ambient occlusion and FXAA; the shadow map size, distance, cascades and softness stayed
  where they were (the feature map's "the preset does not change shadow resolution or
  distance"). They are part of the table now.
- **Window mode and resolution** are new (see above); `Fullscreen` / `SetFullscreen` keep their
  meaning.
- **A preset no longer overwrites Build Settings by accident.** Any change (vsync, fullscreen)
  made the host call `ApplyQuality()`, which applied High over a game's own render settings; it
  now applies only a level the player chose. A level that is already the default (High) is
  applied when chosen, and a level nobody chose is no longer saved to the prefs.
- **Saved settings reach the window.** The player never read `DisplaySettings` at start-up, so a
  saved fullscreen choice only applied after the Settings screen was opened; `Restore()` fixes
  that.
- **Monitor, resolution, refresh and a 10-second revert.** The Settings screen lists the connected monitors and their modes. Apply asks "Keep these settings?" and reverts if nobody answers. A quit during that question restores the previous choice next launch.
- Tests: `display_settings`, `display_screen`.
