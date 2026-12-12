# Modeling benchmark: the baseline (2026-12-11)

Internal record for tracker row MV-19 (`docs/design/automation_capabilities.md`) and section 3 of
`docs/design/modeling_expansion.md`. The harness is `tests/test_model_benchmark.cpp`; the 45 recipes, real-world
size ranges and hand-typed outlines are `tests/model_bench/<category>.json`.

## What was run

`test_model_benchmark` on Linux, headless, Release build at -O1 (about one minute for all 45 models). Every model is
built only through the command table (model.template.make, model.build with parts, model.rig, model.apply), then
every part is unwrapped (model.apply unwrap) and given levels of detail (model.lod), and scored. Pictures (front and
corner, the picture look of model.views) were saved outside the repo with `OKAY_SHOT_DIR`. Nothing was run on Windows.

## How it scores

Measures 0..1, a model passes when every hard gate passes and the weighted score is at least 0.75: integrity (0.20,
gate: no failing row among open_edges unless the model is open, shared_edges, inside_out, zero_area_faces,
self_intersections, spikes), proportions (0.20, gate: every overall and per-part range met; parts found by name on
the faces through Mesh::triPart), topology (0.05, rigged only, gate), silhouette (0.20, gate: front, side and top
overlap each at least 0.80 against our hand-typed outlines), materials and UVs (0.10, gate: UVs present), game
readiness (0.10, gate: triangle budget and three LOD levels), deformation (0.05, rigged only, gate: needs
model.rig.test, which does not exist yet, so it always fails), editability (0.10, gate: one template change or
one part edit leaves at least 95% of the other parts' faces where they were), appearance (0.05, no gate).

## The baseline

Models: 45, passed: 1, average score: 0.76

| Category | Passed | Average score | Gates failed most often |
|---|---|---|---|
| animals | 0/5 | 0.63 | integrity (5), silhouette (5), deformation (4) |
| buildings | 1/5 | 0.81 | integrity (4), proportions (2), silhouette (1) |
| clothing | 0/5 | 0.79 | integrity (5), silhouette (5), proportions (2) |
| furniture | 0/5 | 0.82 | integrity (5), silhouette (5), proportions (2) |
| humans | 0/5 | 0.73 | deformation (5), integrity (5), silhouette (5) |
| machinery | 0/5 | 0.79 | silhouette (5), integrity (2), proportions (1) |
| unfamiliar | 0/5 | 0.76 | silhouette (5), integrity (1), proportions (1) |
| vegetation | 0/5 | 0.73 | integrity (5), silhouette (4), proportions (2) |
| vehicles | 0/5 | 0.76 | silhouette (5), integrity (4), proportions (3) |

| Category | Model | Pass | Score | Integrity | Proportions | Silhouette | Materials | Game ready | Edit | Tris | Cmds | Failing gates |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| humans | adult_standing | no | 0.70 | 0.83 | 0.80 | 0.64 | 0.75 | 0.40 | 1.00 | 2756 | 6 | integrity, proportions, topology, silhouette, deformation |
| humans | child | no | 0.76 | 0.83 | 1.00 | 0.64 | 0.75 | 0.60 | 1.00 | 2788 | 6 | integrity, topology, silhouette, deformation |
| humans | heavy_adult | no | 0.74 | 0.83 | 0.80 | 0.73 | 0.75 | 0.60 | 1.00 | 2628 | 6 | integrity, proportions, topology, silhouette, deformation |
| humans | elderly | no | 0.70 | 0.83 | 0.80 | 0.63 | 0.75 | 0.40 | 1.00 | 2992 | 6 | integrity, proportions, topology, silhouette, deformation |
| humans | armoured_soldier | no | 0.75 | 0.83 | 1.00 | 0.61 | 0.75 | 0.60 | 1.00 | 3132 | 6 | integrity, topology, silhouette, deformation |
| animals | dog | no | 0.60 | 0.83 | 0.25 | 0.54 | 1.00 | 0.60 | 1.00 | 752 | 6 | integrity, proportions, topology, silhouette, deformation |
| animals | horse | no | 0.64 | 0.67 | 0.75 | 0.45 | 1.00 | 0.60 | 1.00 | 660 | 6 | integrity, proportions, topology, silhouette, deformation |
| animals | cat | no | 0.62 | 0.83 | 0.33 | 0.56 | 1.00 | 0.60 | 1.00 | 752 | 6 | integrity, proportions, topology, silhouette, deformation |
| animals | bird_perched | no | 0.53 | 0.67 | 0.33 | 0.42 | 0.75 | 0.60 | 1.00 | 482 | 6 | integrity, proportions, topology, silhouette, deformation |
| animals | fish | no | 0.79 | 0.83 | 1.00 | 0.56 | 0.50 | 0.80 | 1.00 | 440 | 14 | integrity, silhouette |
| vehicles | sedan | no | 0.76 | 0.83 | 0.75 | 0.72 | 0.75 | 0.60 | 1.00 | 916 | 5 | integrity, proportions, silhouette |
| vehicles | pickup | no | 0.72 | 0.67 | 0.75 | 0.70 | 0.75 | 0.60 | 1.00 | 1060 | 5 | integrity, proportions, silhouette |
| vehicles | bicycle | no | 0.72 | 0.67 | 1.00 | 0.34 | 0.75 | 0.60 | 1.00 | 1720 | 20 | integrity, silhouette |
| vehicles | bus | no | 0.80 | 0.83 | 0.67 | 0.81 | 0.75 | 1.00 | 1.00 | 920 | 5 | integrity, proportions, silhouette |
| vehicles | small_aircraft | no | 0.79 | 1.00 | 1.00 | 0.51 | 0.50 | 0.60 | 1.00 | 364 | 29 | silhouette |
| furniture | dining_chair | no | 0.85 | 0.83 | 1.00 | 0.72 | 0.75 | 1.00 | 1.00 | 144 | 5 | integrity, silhouette |
| furniture | armchair | no | 0.76 | 0.83 | 0.80 | 0.60 | 0.75 | 0.80 | 1.00 | 240 | 5 | integrity, proportions, silhouette |
| furniture | desk_with_drawers | no | 0.80 | 0.83 | 0.80 | 0.79 | 0.75 | 0.80 | 1.00 | 160 | 5 | integrity, proportions, silhouette |
| furniture | bookshelf | no | 0.84 | 0.83 | 1.00 | 0.86 | 0.75 | 0.60 | 1.00 | 108 | 5 | integrity, silhouette |
| furniture | bed | no | 0.85 | 0.83 | 1.00 | 0.70 | 0.75 | 1.00 | 1.00 | 276 | 5 | integrity, silhouette |
| buildings | cottage | no | 0.78 | 0.83 | 0.75 | 0.90 | 0.75 | 0.40 | 1.00 | 1176 | 5 | integrity, proportions |
| buildings | townhouse | no | 0.82 | 0.83 | 1.00 | 0.87 | 0.75 | 0.40 | 1.00 | 3360 | 5 | integrity, silhouette |
| buildings | shed | no | 0.69 | 0.83 | 0.25 | 0.91 | 0.75 | 0.60 | 1.00 | 456 | 5 | integrity, proportions |
| buildings | shop_front | no | 0.87 | 0.83 | 1.00 | 0.98 | 0.75 | 0.60 | 1.00 | 1912 | 5 | integrity |
| buildings | stone_tower | yes | 0.88 | 1.00 | 1.00 | 0.84 | 0.50 | 0.80 | 1.00 | 372 | 23 | - |
| machinery | desk_fan | no | 0.82 | 0.83 | 1.00 | 0.74 | 0.50 | 0.60 | 1.00 | 576 | 17 | integrity, silhouette |
| machinery | gear_box | no | 0.87 | 1.00 | 1.00 | 0.78 | 0.50 | 0.80 | 1.00 | 196 | 20 | silhouette |
| machinery | wheelbarrow | no | 0.68 | 1.00 | 0.50 | 0.49 | 0.50 | 0.60 | 1.00 | 184 | 20 | proportions, silhouette |
| machinery | machine_lathe | no | 0.83 | 1.00 | 1.00 | 0.74 | 0.50 | 0.60 | 1.00 | 136 | 23 | silhouette |
| machinery | robot_arm | no | 0.77 | 0.83 | 1.00 | 0.56 | 0.50 | 0.60 | 1.00 | 596 | 23 | integrity, silhouette |
| vegetation | oak | no | 0.60 | 0.67 | 0.25 | 0.65 | 0.75 | 0.60 | 1.00 | 760 | 5 | integrity, proportions, silhouette |
| vegetation | pine | no | 0.71 | 0.67 | 0.67 | 0.73 | 0.75 | 0.60 | 1.00 | 210 | 5 | integrity, proportions, silhouette |
| vegetation | palm | no | 0.71 | 0.83 | 1.00 | 0.32 | 0.75 | 0.40 | 1.00 | 344 | 5 | integrity, silhouette |
| vegetation | bush | no | 0.84 | 0.83 | 1.00 | 0.84 | 1.00 | 0.40 | 1.00 | 192 | 5 | integrity |
| vegetation | potted_plant | no | 0.80 | 0.83 | 1.00 | 0.78 | 0.75 | 0.40 | 1.00 | 236 | 5 | integrity, silhouette |
| clothing | t_shirt | no | 0.82 | 0.83 | 1.00 | 0.74 | 0.75 | 0.40 | 1.00 | 298 | 5 | integrity, silhouette |
| clothing | trousers | no | 0.76 | 0.83 | 0.67 | 0.77 | 0.75 | 0.40 | 1.00 | 432 | 5 | integrity, proportions, silhouette |
| clothing | jacket | no | 0.75 | 0.83 | 0.67 | 0.72 | 0.75 | 0.40 | 1.00 | 346 | 5 | integrity, proportions, silhouette |
| clothing | boots | no | 0.81 | 0.83 | 1.00 | 0.67 | 0.75 | 0.40 | 1.00 | 232 | 5 | integrity, silhouette |
| clothing | hat | no | 0.82 | 0.83 | 1.00 | 0.74 | 0.75 | 0.40 | 1.00 | 112 | 5 | integrity, silhouette |
| unfamiliar | sewing_machine | no | 0.86 | 1.00 | 1.00 | 0.78 | 0.50 | 0.80 | 1.00 | 160 | 20 | silhouette |
| unfamiliar | harp | no | 0.79 | 1.00 | 1.00 | 0.52 | 0.50 | 0.60 | 1.00 | 580 | 17 | silhouette |
| unfamiliar | wind_turbine | no | 0.60 | 0.67 | 0.67 | 0.33 | 0.50 | 0.60 | 1.00 | 512 | 23 | integrity, proportions, silhouette |
| unfamiliar | telescope_tripod | no | 0.80 | 1.00 | 1.00 | 0.32 | 0.75 | 0.80 | 1.00 | 236 | 20 | silhouette |
| unfamiliar | bench_with_lamp | no | 0.74 | 1.00 | 1.00 | 0.41 | 0.50 | 0.40 | 1.00 | 232 | 29 | silhouette |


## After lane B (recipes as data, 2026-12-11)

Same harness, same machine, after lane B: with the new builder alone (model.build now builds through the recipes) the
result was unchanged (45 models, 1 passed, average 0.76). Seven models were then rewritten as one model.recipe.make
call each, with a model.recipe.edit as their one change: the dining chair, the shop front and the five clothing items
(now garments of their own, not the clothing part of the template human; they are not fitted to the benchmark adult).
Result: **45 models, 7 passed, average 0.77**. Passing now: dining chair 0.89, shop front 0.87, stone tower 0.88,
t-shirt 0.87, trousers 0.87, jacket 0.88, hat 0.86; the boots miss the outline gate (front 0.80,
side 0.89, top 0.72: the hand-typed front and top outlines ask for different boot widths). The rewritten models pass integrity because each part is its own object (no crossing faces inside
one mesh), and editability because a recipe edit rebuilds only the parts it changes. The cat, the unfamiliar five and
the other stand-ins were not rewritten (not done: their outlines need more shaping work than this round had).

## After lane C (curves, constraints, deform, 2026-12-11)

Same harness, same machine, on lane C's branch (on top of lane B). Before any model was rewritten, the new curve
code (the sweep under pipes now uses double-reflection frames) left the result unchanged: 45 models, 7 passed, average
0.768. Two models were then rewritten with the new shapes, each one model.recipe.make call with one model.recipe.edit
as its change: the potted plant (the pot and the foliage as `revolve` shapes, the foliage given a slight `lattice` twist
as a part step) and the harp (the sound box as a `loft` through four sections that narrow toward the neck, the neck as
a `sweep` with a scale list). Result: **45 models, 8 passed, average 0.772**. The potted plant passes (0.80 to 0.91:
integrity 1.00, outlines 0.90); the harp scores 0.84 (was 0.79; its parts are now sound, integrity 1.00) but still misses
the outline gate (front 0.72, side 0.85, top 0.56: its hand-typed side and top outlines ask for opposite slants of the
sound box, so mirroring it trades one for the other). `OKAY_BENCH_ONLY=id,id` builds and scores only those models while
working on them. Not done: the vehicles, the palm, the boots and the other stand-ins were not rewritten with the new
shapes in this round.

## After lane D (organic modeling and rigging, 2026-12-11)

Same harness, same machine. The humans and animals are now made with `model.character.make` (our own base meshes of
four-sided faces, shape targets mixed by sliders and presets, the plan's skeleton with heat weights and the skin
blending the bend test picks); their edit is one `model.target.mix` (a bigger head; a longer tail). The soldier is the
average adult in a fitted shirt, boots and a cap (`model.character.dress`). The oak is the tree template's new
`grown` start (branches by space colonisation). `model.rig.test` now exists, so the deformation gate is judged. Two
harness fixes: the deformation measure runs `model.rig.test` on every skinned object, and the combined mesh keeps
its polygons (Mesh::Combine into an empty mesh dropped `polyFace`, so the topology measure saw triangles where the
model has four-sided faces).

Before (lane B's run): **45 models, 7 passed, average 0.77**; humans 0/5 at 0.73, animals 0/5 at 0.63, vegetation 0/5 at
0.73, clothing 4/5 at 0.87. After: **45 models, 7 passed, average 0.81**; humans 0/5 at 0.85, animals 0/5 at 0.85,
vegetation 0/5 at 0.75, clothing 4/5 at 0.87 (unchanged: the clothing rows are lane B's garments).

| Category | Model | Pass | Score | Integrity | Proportions | Silhouette | Materials | Game ready | Edit | Tris | Cmds | Failing gates |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| humans | adult_standing | no | 0.87 | 1.00 | 1.00 | 0.67 | 0.50 | 0.80 | 1.00 | 14944 | 6 | silhouette |
| humans | child | no | 0.87 | 1.00 | 1.00 | 0.69 | 0.50 | 0.80 | 1.00 | 14944 | 6 | silhouette |
| humans | heavy_adult | no | 0.81 | 0.83 | 0.80 | 0.74 | 0.50 | 0.80 | 1.00 | 14944 | 6 | integrity, proportions, silhouette, deformation |
| humans | elderly | no | 0.87 | 1.00 | 1.00 | 0.69 | 0.50 | 0.80 | 1.00 | 14944 | 6 | silhouette |
| humans | armoured_soldier | no | 0.82 | 1.00 | 1.00 | 0.55 | 0.50 | 0.60 | 1.00 | 30304 | 21 | silhouette, game_ready, deformation |
| animals | dog | no | 0.85 | 1.00 | 1.00 | 0.67 | 0.50 | 0.60 | 1.00 | 14336 | 6 | silhouette |
| animals | horse | no | 0.85 | 1.00 | 1.00 | 0.59 | 0.50 | 0.80 | 1.00 | 14336 | 6 | silhouette |
| animals | cat | no | 0.85 | 1.00 | 1.00 | 0.58 | 0.50 | 0.80 | 1.00 | 14336 | 6 | silhouette |
| animals | bird_perched | no | 0.81 | 1.00 | 1.00 | 0.66 | 0.50 | 0.60 | 1.00 | 10880 | 6 | topology, silhouette, deformation |
| animals | fish | no | 0.87 | 1.00 | 1.00 | 0.68 | 0.50 | 0.80 | 1.00 | 5632 | 6 | silhouette |
| vegetation | oak | no | 0.71 | 0.50 | 1.00 | 0.56 | 0.75 | 0.60 | 1.00 | 7160 | 5 | integrity, silhouette |
| vegetation | pine | no | 0.71 | 0.67 | 0.67 | 0.73 | 0.75 | 0.60 | 1.00 | 210 | 5 | integrity, proportions, silhouette |
| vegetation | palm | no | 0.71 | 0.83 | 1.00 | 0.32 | 0.75 | 0.40 | 1.00 | 344 | 5 | integrity, silhouette |
| vegetation | bush | no | 0.84 | 0.83 | 1.00 | 0.84 | 1.00 | 0.40 | 1.00 | 192 | 5 | integrity |
| vegetation | potted_plant | no | 0.80 | 0.83 | 1.00 | 0.78 | 0.75 | 0.40 | 1.00 | 236 | 5 | integrity, silhouette |
| clothing | t_shirt | yes | 0.87 | 1.00 | 1.00 | 0.88 | 0.50 | 0.80 | 1.00 | 36 | 11 | - |
| clothing | trousers | yes | 0.87 | 1.00 | 1.00 | 0.88 | 0.50 | 0.80 | 1.00 | 36 | 11 | - |
| clothing | jacket | yes | 0.88 | 1.00 | 1.00 | 0.92 | 0.50 | 0.80 | 1.00 | 48 | 14 | - |
| clothing | boots | no | 0.86 | 1.00 | 1.00 | 0.80 | 0.50 | 0.80 | 1.00 | 48 | 14 | silhouette |
| clothing | hat | yes | 0.86 | 1.00 | 1.00 | 0.87 | 0.50 | 0.60 | 1.00 | 204 | 8 | - |

What it says: the adult, child, elderly, dog, horse, cat and fish now pass every gate except the outline (overlap 0.58
to 0.69 against our coarse hand-typed outlines, which draw, for example, a head a third as wide as the body); they are
closed, made of four-sided faces, in their real size ranges, keep every joint bent 90 degrees, and their one edit
leaves every other part exactly where it was. Still failing more: the heavy adult (arms pass through the body at rest,
13 of 14 joints, wider than its range), the soldier (two models' triangles add up past the 15,000 budget; 6 of the 56 joints of its four skins (body and
three garments) fail the bend test), the eagle (7 of 14 joints lose more than 10% of their volume) and the trees (grown
branches are separate tubes that pass through each other where they join; the other four trees are unchanged).

## Lanes A, C and D together (2026-12-11)

Same harness, on the branch that joins lanes A, C and D on top of main (lane B merged as #1738), built with -O1.
Result: **45 models, 8 passed, average 0.811** (lane C alone: 8, 0.772; lane D alone: 7, 0.81). By category: humans
0/5 at 0.85, animals 0/5 at 0.85, vehicles 0/5 at 0.76, furniture 1/5 at 0.83, buildings 2/5 at 0.81, machinery 0/5 at
0.80, vegetation 1/5 at 0.77, clothing 4/5 at 0.87, unfamiliar 0/5 at 0.77. The passes are the dining chair, the shop
front, the stone tower, the potted plant, the t-shirt, the trousers, the jacket and the hat. Lane A's exact boolean and
crossing repair are not used by the recipes yet (`OKAY_BENCH_REPAIR=1` runs model.repair on every part first, to measure
it; not run for this table), so the many integrity failures from parts passing through each other are unchanged.

## After lane E (surface look, 2026-12-11)

Same harness, on lane E's branch (on top of lanes A, C and D), built with -O1; the recipes were not changed. Two engine
changes move the numbers: the finish's `model.apply unwrap` now cuts by place (between parts and slots, at sharp
edges, the unwrapper's own cuts on the hidden sides, uneven pieces split by facing, each part's pieces packed together),
and a template slot now carries its colour in the slot table (the faces already had it). Before (same machine, same
day): **45 models, 8 passed, average 0.81**, materials score 0.60 on average; models with more than 2% stretched
triangles 28, with density spread over 0.25 31, with a slot and no colour 13. After: **45 models, 8 passed, average
0.85**, materials 0.89 on average; stretched 0, density spread over 0.25 19, slot with no colour 0. The run took
325 s against 321 s before.

| Category | Passed | Average score before | after | Materials before | after |
|---|---|---|---|---|---|
| animals | 0/5 | 0.85 | 0.90 | 0.50 | 1.00 |
| buildings | 2/5 | 0.81 | 0.84 | 0.65 | 0.90 |
| clothing | 4/5 | 0.87 | 0.92 | 0.50 | 0.85 |
| furniture | 1/5 | 0.83 | 0.86 | 0.70 | 0.95 |
| humans | 0/5 | 0.85 | 0.89 | 0.50 | 0.95 |
| machinery | 0/5 | 0.80 | 0.83 | 0.50 | 0.75 |
| unfamiliar | 0/5 | 0.77 | 0.80 | 0.60 | 0.75 |
| vegetation | 1/5 | 0.78 | 0.80 | 0.75 | 1.00 |
| vehicles | 0/5 | 0.76 | 0.78 | 0.70 | 0.90 |

The 19 density failures left are models made of several part objects (machinery, the unfamiliar five, the bicycle,
the aircraft, garments, the soldier): each object's wrap fills its own square, so a small part gets more texels per
metre than a big one. Layered materials (model.material preset) are not used by the recipes: the benchmark does not
score how a material looks, and the recipes are lane F's; their pictures were looked at by hand instead.

## Lane F: references from real proportions, model.inspect, model.fix (2026-12-11)

**References.** The hand-typed outline rows (5 to 46 rows, front, side and top typed apart, so they disagreed: the harp's
side and top slanted opposite ways, the boots' front and top asked for different widths) are gone. Each model now has a
`reference`: a rough 3D stand-in of the real thing in metres, facing +Z, and its three outlines are drawn from that one
stand-in with the same ViewModel the model is drawn with, so they always agree. How each was made is its `from` line:
humans from the `human` body plan (height, heads tall: an adult 7.5, a six-year-old about 5.75; shoulder, hip and waist
breadths; chest depth; inside leg 0.47 of the height; arms 10 degrees out; the elderly with a 12 degree stoop), dogs,
horses and cats from the `quadruped` plan (withers height, body length against it, chest depth, neck and head lengths and
angles, tail), everything else from a few boxes, balls, rods, rings and extruded outlines with real sizes (a sedan 4.8 x
1.85 x 1.45 m on 0.66 m wheels, a dining chair seat at 0.46 m with 35 mm legs, a 2 MW turbine's 40 m tapered blades).
For the machinery and the unfamiliar five, which are given as written specs, the layout (which side the lamp or the hand
wheel is on) follows the spec and the sizes are real ones. No reference was adjusted to a model's result. With
OKAY_SHOT_DIR the harness saves each view as an overlay picture (grey both, red model only, blue reference only).

Same build, old rows against new references (OKAY_BENCH_DIR scores the old files): **45 models, 8 passed, average
0.811 -> 8 passed, average 0.826**; outline score over all 45: 0.700 -> 0.772.

| Category | Passed | Average score | Outline score |
|---|---|---|---|
| animals | 0/5 -> 0/5 | 0.85 -> 0.86 | 0.64 -> 0.70 |
| buildings | 2/5 -> 2/5 | 0.81 -> 0.81 | 0.89 -> 0.91 |
| clothing | 4/5 -> 2/5 | 0.87 -> 0.87 | 0.87 -> 0.86 |
| furniture | 1/5 -> 0/5 | 0.83 -> 0.82 | 0.78 -> 0.75 |
| humans | 0/5 -> 0/5 | 0.85 -> 0.87 | 0.67 -> 0.75 |
| machinery | 0/5 -> 2/5 | 0.80 -> 0.84 | 0.66 -> 0.86 |
| unfamiliar | 0/5 -> 1/5 | 0.77 -> 0.82 | 0.51 -> 0.75 |
| vegetation | 1/5 -> 1/5 | 0.78 -> 0.78 | 0.67 -> 0.71 |
| vehicles | 0/5 -> 0/5 | 0.76 -> 0.76 | 0.62 -> 0.65 |

Passing now: shop front, stone tower, gear box, lathe, potted plant, boots, hat, sewing machine. What changed and why
(read from the overlay pictures): the people and animals overlap more (0.67 to 0.75 for people) because the references
now have real head and limb sizes; they still miss 0.80 mainly on pose (the template horse holds its tail straight out,
the reference's hangs) and limb thickness. The dining chair falls from 0.93 to 0.58 and leaves the passing set: its legs
are 10 cm square, a real dining chair's about 3.5 cm, which the old 9-column rows could not show. The t-shirt, trousers
and jacket fall under 0.80: they are boxes, the references are garments as worn (round body, sleeves hanging 10 degrees
out). Thin things (bicycle, telescope, wind turbine, bench with lamp) rise a lot, since their references are now the
real thin shapes at the same scale as the model. The palm (0.30) and the aircraft (0.47) are the worst: the template
palm's fronds and the plane's mid wing differ from a coconut palm and a low-wing light aircraft.

**model.inspect** runs on every model after scoring: its brief card is 374 bytes on average, 478 at most (all under
1 KB). **model.repair keeps the picture wrap now**: with OKAY_BENCH_REPAIR=1 the materials score is 0.594 against 0.600
without the repair (the old weld took it from 0.75 to 0.25), integrity 0.907 -> 0.921, 10 models pass (8 without).

**model.fix** (`OKAY_BENCH_FIX=1`: one model.fix call on each model before the finish): **45 models, 10 passed, average
0.837** (without it 8 passed, 0.826); integrity 0.907 -> 0.921, materials 0.600 -> 0.672, game readiness 0.680 -> 0.693;
model.inspect's own score over the 45 fixes went 0.709 -> 0.827 on average. Newly passing: the desk fan and the robot arm.
Not fixed by it, and said so in its answer: sizes, outlines, thin walls, tiny pieces, and crossings whose cut would open
the model. Known problem: the crossing cut (lane A's ResolveSelfCrossings, run by model.repair and so by model.fix) takes
551 s on the bed, 131 s on the palm and 39 s on the shed (the plain model.repair takes as long); every other model takes
seconds (fixed in round G, below: the same results in under a second).

## Round G: fast crossing repair, recipes that use the new tools (2026-12-11)

Same harness on the branch that joins lanes E and F (on lanes A to D), built with -O1. "Before" is this branch after
the merge with the old recipes (`OKAY_BENCH_DIR` pointing at them), "after" the recipes below; both with the same build.

**Crossing repair speed.** The cut-line flips inside a crossed face could go round in a circle on rounded places until a
step limit of 40 x (faces + 8)^2; that was nearly all of the time. Once a face's triangles repeat an earlier step's, the
triangles the limit would stop on are worked out from the circle, so the result is the same to the bit (output hashes
compared on the shed, the palm, the bed and all 143 boolean results of test_model_boolean). With model.repair run first
(`OKAY_BENCH_REPAIR=1`): the shed 38.6 s -> 0.1 s, the palm 139 s -> 0.2 s, the bed 563 s -> 0.1 s; test_model_boolean
246 s -> 7.4 s. In the whole `OKAY_BENCH_FIX=1` run the bed, the shed and the palm now take 3 to 5 s each, building and
scoring included.

**Recipes.** Built to the real sizes in each entry's `from` line (the references were not changed):
- dining chair: 35 mm legs and back posts, a 40 mm seat at 0.46 m, a back panel between the posts (was 10 cm legs and
  a 10 cm seat); worn-wood preset on the seat and back.
- t-shirt, trousers, jacket: garments as worn, lofted from rounded rings (a round body 0.44 / 0.46 m across with a
  shoulder dome, sleeves and legs as tapered tubes hanging 10 degrees out, a collar on the jacket) instead of boxes;
  cloth and leather presets. Editing a sleeve or the leg flare still rebuilds only that part.
- sedan and pickup: recipes instead of the car template: a body lofted from rounded cross-sections front to back, a
  glass cabin (glass-like preset), four wheels (one `wheel` parameter, the edit), lights, and for the pickup an open load
  bed with sides and a tailgate; painted-metal preset on the body.
- small aircraft: a low wing at 0.95 m (was a mid wing), a swept fin lofted from two sections, main gear on struts out to
  1.26 m and a nose wheel on its strut where the spec puts them; painted-metal fuselage and wing.
- wheelbarrow: a tray lofted from its real bottom and top (0.45 / 0.55 m wide, 0.3 m deep), a 0.4 m wheel, handles
  from the wheel to grips at 0.55 m, legs; painted-metal tray, rubber wheel.
- model.fix added as a step where a user would run it after making a model with problems (the template car, bus,
  furniture, buildings, the fan, the robot arm, the trees but the oak, the wind turbine). On the oak it made things
  worse (its edit no longer kept the other parts) and was taken out again.

| Category | Passed before | after | Average before | after | With model.fix first: passed before | after | Average before | after |
|---|---|---|---|---|---|---|---|---|
| animals | 0/5 | 0/5 | 0.92 | 0.92 | 0/5 | 0/5 | 0.92 | 0.92 |
| buildings | 2/5 | 2/5 | 0.85 | 0.85 | 2/5 | 2/5 | 0.85 | 0.85 |
| clothing | 2/5 | 5/5 | 0.92 | 0.94 | 2/5 | 5/5 | 0.92 | 0.94 |
| furniture | 0/5 | 1/5 | 0.85 | 0.88 | 0/5 | 1/5 | 0.86 | 0.88 |
| humans | 0/5 | 0/5 | 0.91 | 0.91 | 0/5 | 0/5 | 0.91 | 0.91 |
| machinery | 2/5 | 5/5 | 0.87 | 0.92 | 4/5 | 5/5 | 0.88 | 0.92 |
| unfamiliar | 1/5 | 1/5 | 0.85 | 0.86 | 1/5 | 1/5 | 0.86 | 0.86 |
| vegetation | 1/5 | 1/5 | 0.81 | 0.83 | 1/5 | 1/5 | 0.81 | 0.81 |
| vehicles | 0/5 | 2/5 | 0.79 | 0.88 | 0/5 | 2/5 | 0.79 | 0.88 |
| **all 45** | **8** | **17** | **0.863** | **0.887** | **10** | **17** | **0.866** | **0.884** |

Outline score over all 45: 0.772 -> 0.818. Newly passing: sedan, pickup, dining chair, wheelbarrow, desk fan and robot
arm (model.fix as a step), t-shirt, trousers, jacket. The whole run takes 371 s (was 326 s; the presets bake pictures, and the two runs went side by side on one machine).

Engine and harness changes found on the way: model.material with a preset or layers now unwraps a model whose picture
wrap lies outside 0..1 (lofts and sweeps lay theirs by length, so a baked picture covered no texel and the command
failed); the harness counts a part with a baked colour picture as coloured, and its pictures paint each part as the game
shows it (face colours, else the baked picture at each face's middle, else the renderer colour; the picture view draws
face colours only, so part objects used to come out grey).

Not done in this round (they need the generators, not the recipes): people and animals (all fail on outlines: the cat
0.56 with a heavy body, the horse's tail held straight out where a horse's hangs, and the template base meshes' limb
thickness; trying other sliders on the cat did not help), the eagle's rig (7 of 14 joints), the heavy body's arms
touching its sides, the grown tree branches overlapping at their joins, the clothing generator's crossings at the
crotch and under the arms, the bus (its mirrors make it 2.75 m wide against 2.4 to 2.6), the bicycle and the palm.
Known problem seen in both runs: with model.fix run on the desk fan and the gear box built after it, the lathe built next
is scored "pivot off" (alone it is at the foot); not looked into.

## Round H: the body generators, the palm, the bus, the bicycle (2026-12-11)

Same harness, built with -O1. "Before" is round G's recorded result for this branch's start (the same commit; not
re-run here), "after" two full runs of this branch (normal and `OKAY_BENCH_FIX=1`). No reference was changed.

| Category | Passed before | after | Average before | after | With model.fix first: passed before | after | Average before | after |
|---|---|---|---|---|---|---|---|---|
| animals | 0/5 | 0/5 | 0.92 | 0.92 | 0/5 | 0/5 | 0.92 | 0.92 |
| buildings | 2/5 | 2/5 | 0.85 | 0.85 | 2/5 | 2/5 | 0.85 | 0.85 |
| clothing | 5/5 | 5/5 | 0.94 | 0.94 | 5/5 | 5/5 | 0.94 | 0.94 |
| furniture | 1/5 | 1/5 | 0.88 | 0.88 | 1/5 | 1/5 | 0.88 | 0.88 |
| humans | 0/5 | 2/5 | 0.91 | 0.93 | 0/5 | 2/5 | 0.91 | 0.93 |
| machinery | 5/5 | 5/5 | 0.92 | 0.93 | 5/5 | 5/5 | 0.92 | 0.93 |
| unfamiliar | 1/5 | 1/5 | 0.86 | 0.86 | 1/5 | 1/5 | 0.86 | 0.86 |
| vegetation | 1/5 | 1/5 | 0.83 | 0.85 | 1/5 | 1/5 | 0.81 | 0.82 |
| vehicles | 2/5 | 2/5 | 0.88 | 0.91 | 2/5 | 2/5 | 0.88 | 0.91 |
| **all 45** | **17** | **19** | **0.887** | **0.895** | **17** | **19** | **0.884** | **0.892** |

Outline score over all 45: 0.818 -> 0.832. Newly passing: the average adult (outlines 0.80 / 0.84 / 0.84) and the
elderly adult (0.82 / 0.84 / 0.85).

What changed (each read from the outline overlays, red model only, blue reference only):
- Human base mesh: the arms hung from shoulders 6 cm wider each side than a real adult's; the shoulder ring and the arm
  root came in and the arms hang 9.5 degrees out (was 8), the legs 1 cm closer. A stooped body (the elderly) carries its
  neck and head further forward above the shoulders, and its arms now follow the shoulders forward (they were placed
  by mistake with the lean added to their height, so they hung behind the body). New `foreAngle`: the heavy body's
  upper arms go out round the belly (17 degrees, root 6.5 cm out) and its forearms hang nearly straight (4 degrees),
  so its arms no longer touch its sides (14 of 14 joints keep their shape, was 13) and its width is inside its range
  (was 0.91 m, range 0.5 to 0.8).
- Quadruped: a new `tail_down` target and `tailHang` slider (the horse's and cow's tails hang from the dock), legs
  thinner and nearer the ends and the middle of the body, the body narrower at the hips and shoulders, a `headDrop`
  (the horse's head points down), the cat on a shorter neck with a shorter tail, the horse with a longer body. The
  dog, horse and cat still miss the outline gate (0.77, 0.76, 0.59).
- `model.character.make` takes `detail: low` (one round of smoothing fewer, about a quarter of the faces); the soldier
  is made at low detail, so body and three garments are 7,800 triangles (was 30,336, over its 15,000 budget). The
  model is now set to what its blend shapes mix (base plus each weighted target), so a later model.target.mix moves
  only the corners of the targets it changes: the horse's one tail edit had moved two legs by rounding (kept 0.91).
- Fitted clothing: each garment corner also stops short of the body face that a ray along its push meets (creases
  where the smoothed normals no longer face each other), and a shell that still crosses itself is joined by the exact
  union when that leaves it closed. Trousers and shorts: 119 crossing faces -> 0. Long sleeves and jacket: 423 -> 212
  (the union could not place every cut under the arms, so they keep their crossings; not done).
- Grown tree: each branch is one lofted tube from its fork to its tip (side branches start inside their parent), and
  the tubes are joined by the exact union when that leaves the surface closed. It does in 4 of the 48 trees of the
  template test; in the others (and the benchmark oak) the cuts at the twig forks cannot all be placed, so the tubes
  are kept crossing (integrity unchanged; not done).
- Palm: fronds arch up from the crown and droop to their tips as lofted blades with depth (were flat boxes pointing
  down), placed between the axes; the recipe is at the reference's size (12 m, trunk 0.25 m, lean 0.05). Outlines
  0.36 -> 0.65 (fails: front 0.60, side 0.49).
- Bus: a `folded` mirror design (folded flat against the side, within 4 cm of it), the recipe at 2.45 m wide: 2.56 m
  with mirrors, inside 2.4 to 2.6 (was 2.75); it now fails only integrity (571 crossing faces model.fix cannot cut).
- Bicycle: rebuilt from a road bike's usual geometry (0.65 m wheels drawn round, 0.41 m chainstays, 73.5 and 72.5
  degree seat and head tubes, each tube its own part): integrity passes (it had two zero-area faces), outlines 0.57 ->
  0.52 (thin tubes a cell off the reference's own layout score near nothing; not done).
- Harness: `OKAY_BENCH_WHERE=1` prints which parts the crossing faces belong to, which parts an edit moved and, when
  the pivot is off, where the model and its parts stand.
- The lathe's "pivot off" after model.fix: no state leaked from the fan or the gear box. The lathe's middle is exactly
  5% of its depth off its centre (the carriage stands 5 cm forward), the limit of the pivot check; built third, its
  root stands on free ground away from the origin (z -1.8 m, the earlier models hold the first spots), and the rounding
  of moving its parts into the root's space tipped 0.025 over 0.025. The check now allows a millionth of the size for
  that rounding; the lathe scores "foot" in both runs.
- Eagle: broader feathered thighs (volume change of the thighs 26% -> 23%); still 7 of 14 joints (not done).

Not done in this round: the child (front outline 0.61: the reference gives a six-year-old arms 3.5 of its heads long,
0.70 m, an adult's proportion; a real six-year-old's are about 0.45 m, so the model keeps real arms; flagged, the
reference is not changed here), the heavy adult (0.77 / 0.76 / 0.80), the soldier (outline front 0.74, 55 of 56
joints, slivers 1.5% at low detail), the eagle's rig (7 of 14: moving its leg and wing joints off the body did not help), the
dog, horse, cat and fish outlines (0.77, 0.76, 0.59, 0.78), the bus's crossings, the oak's crossings.

## Round I: the child reference, cut lines where three faces meet, the four-legged bodies (2026-12-11)

Same harness, built with -O1. "Before" is this branch's start (round H's last commit) re-run here with the recipes of
that commit (`OKAY_BENCH_DIR`), "after" this branch, normal and `OKAY_BENCH_FIX=1`.

<!-- round I table -->
| Category | Passed before | after | Average before | after | With model.fix first: passed before | after | Average before | after |
|---|---|---|---|---|---|---|---|---|
| animals | 0/5 | 0/5 | 0.92 | 0.92 | 0/5 | 0/5 | 0.92 | 0.92 |
| buildings | 2/5 | 2/5 | 0.85 | 0.89 | 2/5 | 2/5 | 0.85 | 0.89 |
| clothing | 5/5 | 5/5 | 0.94 | 0.94 | 5/5 | 5/5 | 0.94 | 0.94 |
| furniture | 1/5 | 2/5 | 0.88 | 0.88 | 1/5 | 2/5 | 0.88 | 0.87 |
| humans | 2/5 | 3/5 | 0.93 | 0.93 | 2/5 | 3/5 | 0.93 | 0.93 |
| machinery | 5/5 | 5/5 | 0.93 | 0.93 | 5/5 | 5/5 | 0.93 | 0.93 |
| unfamiliar | 1/5 | 1/5 | 0.86 | 0.86 | 1/5 | 1/5 | 0.86 | 0.86 |
| vegetation | 1/5 | 2/5 | 0.85 | 0.87 | 1/5 | 2/5 | 0.82 | 0.85 |
| vehicles | 2/5 | 2/5 | 0.91 | 0.91 | 2/5 | 2/5 | 0.91 | 0.91 |
| **all 45** | **19** | **22** | **0.895** | **0.904** | **19** | **22** | **0.892** | **0.900** |

Outline score over all 45: 0.832 -> 0.838.
<!-- end round I table -->

What changed:
- The child's reference was wrong, not the model (coordinator decision): it gave a six-year-old an adult's arms, 3.5 of
  its heads (0.70 m). It now has a `reach` (shoulder joint to fingertip) of 0.41 of the height, 0.47 m (a young child's
  arm span is a little under its height), and limbs 0.65 as thick per head as an adult's (a child's head is large for
  its body; its upper arm is about 17 cm round, thigh 30 cm, calf 22 cm), from general knowledge of child growth, worked
  out without looking at the model. The harness's human plan takes `reach` (default 3.5 heads, as before). The child
  passes (outlines 0.82 / 0.80 / 0.80, was 0.61 / 0.84 / 0.81).
- The exact boolean and the crossing repair: where three faces cross each other at one point (a board in a case, a
  wall on its base, a branch at a fork), the cut line of the first two and the cut line of the first and the third
  cross inside the first face. The old code had no point there, so one of the two lines could not become an edge and
  was dropped ("cut lines could not be placed after rounding"): the joined surface had holes, and model.fix refused the
  repair. Now each such point is made once for the three faces and every cut line through it is split there (two
  faces in parallel planes never make one). A new test, three bars crossing, failed before (6 lines dropped, not
  closed, volume 0.934 for 0.834) and passes now. The bookshelf and the bush now pass; the cottage's repair drops no line
  any more (304 before) but is still refused (29 open edges at the left wall's foot: not done).
- Recipes at the reference's sizes: the cottage 9 by 7 m with a 40 degree roof (height 4.84 m was under its range),
  the shed 2.4 by 1.8 m with an apex roof over its door (it was the template's 4 by 3 m; the building template now
  takes a width and depth down to 1.5 m, was 3), the pine 18 m (9.96 m was under its range). The cottage and the shed
  now fail only their crossings.
- Four-legged bodies: the body is rounded toward an oval across (it was a box with rounded corners: the front outline's
  top corners were model only) and the legs stand under the outer part of the chest and hips (they stood near the
  middle; the gap between them was model only). Dog front 0.78 -> 0.84, horse 0.72 -> 0.78, cat 0.61 -> 0.66.
- Harness: `OKAY_BENCH_WHERE=1` also prints what a recipe's model.fix would not change and why, and which joints lose
  their shape in model.rig.test; the repair's refusal now says how many cut lines could not be placed.

Not done in this round (so far): the cottage, townhouse and shed crossings (the cottage's repair is refused for 29 open
edges where the left wall stands on the base: a piece of the base's top under the wall stays joined to the rest of the
top); the bus (2 cut lines still unplaced) and the bed (27); the grown oak; the eagle's rig (7 of 14: model.rig.test
now names them, chest, thighs, feet and wings lose 11 to 24% of their volume); the dog, horse, cat and fish outlines
(sides 0.72, 0.65, 0.42, 0.77); the heavy adult and the soldier; the bicycle, the unfamiliar models; the desk (after the
repair now cuts its crossings it keeps 6 faces with no area; its "storage" part is the template's "drawers"); the wind
turbine's "long" range (75 to 95 m) cannot be met by its own reference, whose 41 m blades span 71 m across: flagged,
not changed.

## What it says (in plain words)

- Only the stone tower passes. Most models fail on two things: **parts that pass through each other** (32 of 45
  models: our templates join touching boxes and tubes without cutting them, so the check finds crossing faces)
  and **outlines** (no model category reaches 0.80 on all three sides; thin shapes such as a bicycle, a telescope,
  a wind turbine or a palm score lowest, partly because the hand-typed outlines are coarse).
- Every rigged model fails deformation: there is no bend test yet (M-40). The template humans and animals also fail
  topology (few four-sided faces).
- Proportions: the dog, cat, bird and oak are the furthest from real sizes (the oak is 7.9 m, real oaks start at
  about 8 m; the bird template is an eagle with spread wings, not a perched bird).
- Materials: every part gets UVs from the finish. 27 of 45 have a face in a material slot with no colour set (the
  templates number slots without a table), 12 have more than 2% stretched faces and 14 an uneven texel density
  (spread over 0.25).
- Game readiness: every model is inside its triangle budget and gets three LOD levels, but at the third level 26 of
  45 lose the outline (overlap under 0.80), and the per-part box colliders are more than 25% over the model's
  volume on 35 of 45 (median 1.83 times; the wind turbine's thin blades 36 times).
- Editability passes on every model: with part ids on the faces, a template change or a one-part edit left every
  other part's faces where they were. (The finish's unwrap counts as a hand edit, so the benchmark passes
  edited: discard to model.template.set.)
- Limits of the harness: numbers cannot judge "looks professional"; the outlines are coarse (5 to 46 rows);
  clothing is scored as the clothing part of the template human, not a separate garment.

## Not done yet

Answer bytes per model are recorded but not gated, and the benchmark is not yet the gate for any tracker row turning
Tested.
