# Modeling expansion: audit and plan (2026-12-11)

Internal record. Owner's request of 2026-12-11: expand our own modeling system so an outside AI (Claude through MCP and
the in-editor chat) can make professional-quality 3D models with OkayEngine's own deterministic, programmable tools. No
model training, no neural generators, no outside 3D services, no third-party code or dependencies (rule 19a).

**State.** This is an audit and a plan. Nothing here is built yet. The audit was made by reading branch
`claude/modeling-audit` (open PR #1730, commit 1ad9307c7) and, read-only, the unmerged quality round in the
`claude/automation-modeling-3` worktree (picture look for `model.views`, isotropic retopology, sculpt recipes; it uses
tracker rows M-24 to M-26 and MV-13). No code was built or run for this note. Statuses below are copied from the tracker
(`automation_capabilities.md`, sections M and MV) and from reading code; "quality" notes are my reading of the code and
its own comments, not new measurements.

The tracker stays the one list of status. New rows for the gaps are M-27 onward and MV-14 onward there. This note says
why and how; the tracker says what is done.

## 0. What we have, in one paragraph

One mesh type (`okay::Mesh`, `Render/Mesh.hpp`) with a polygon form (`PolyMesh`). One table of operations
(`ModelOps()`, 46 rows: push out, inset, bevel, loop cut, crease, Catmull-Clark subdivision, sculpt with ten brushes and
dynamic detail, multires, displace, simplify, quad and voxel remesh, bisect, voxel boolean, mirror, arrays, unwrap
(LSCM), pack, slots). About 29 `model.*` commands (`editor/AutomationModeling.cpp`, `AutomationModelBuild.cpp`):
shape, apply (step lists), build (parts with real sizes), measure, check (17 health rows), compare (sizes, symmetry,
outlines), views (text outlines and PNGs), repair, bake (normal, displacement, AO), lod, collision, rig (chain, humanoid,
custom; distance weights), material (12 made-in-code textures), to_game_ready, sculpt, template.* (26 guided templates
from fence to human, robot, creature, car, tree, building). A Modifiers component (Mirror, Array, Subdivision,
Solidify, Bevel, voxel Boolean, Decimate, Displace, Curve Array) with no command. Bezier curves (pipe, sweep, ribbon).
Every command is one undo step, reachable from MCP, the chat, scripts and the link.

It is a good base for blocking out props and for checking results. It is not yet a professional modeling kernel: the
boolean is blocky, there is no signed-distance (volume) modeling, no lofts or surfaces, no constraints, no part ids on
the mesh, recipes are C++ code or flat part lists, the modifier stack cannot be driven by commands, rig weights are by
distance, and there is no benchmark that judges how good a model really is.

## 1. The 15 areas

Status words as in the tracker: Tested, Implemented, Incomplete, Missing. "Source" names the paper, manual or document an
idea comes from (section 5 has the IP notes).

### 1.1 Advanced mesh creation and manipulation

- **Exists.** `ModelOps` rows for vertex, edge and face editing (M-1 to M-3, Tested); `PolyOps` (loop and ring select,
  loop cut, edge slide, dissolve, bridge, bevel, knife); `SelectOps` (grow, shrink, similar, by direction, area, slot);
  `MeshDescribe` `PickFaces` (by rule); `EditTransform`; 60 built-in shapes in `Mesh` (`Box` .. `Windmill`).
- **Missing or weak.**
  - Selection by topology is by triangle numbers. A long edit chain must re-pick after every op; there is no stable
    "the faces this op made" handle across a whole recipe (the op result lists new triangles, but nothing names them).
  - No spin, screw-along-path, extrude-along-curve for a picked region, no edge-loop slide by distance, no "grid fill"
    of a loop, no shrink/fatten, no vertex-group style weights other than the sculpt mask.
  - Some `Mesh` built-in shapes (`Tree`, `House`, `Fence`, `StreetLamp`, `Rock`) do the same job as guided templates of
    the same name. That is a duplicate to compare and merge (rule 19d).
- **Reference ideas.** Blender manual, Mesh Editing chapter (spin, screw, grid fill, shrink/fatten, vertex groups);
  Botsch et al., *Polygon Mesh Processing* (2010), half-edge operations.

### 1.2 Parametric and procedural modeling

- **Exists.** `model.shape` (parametric primitives), `Guided` templates (26, Tested; parameters, slots, designs,
  start designs, `Randomise` with a seed, `constrain` rules), parts recipes in `AutomationModelBuild.cpp` (bench,
  stool, lamps, bottle, mug, vase, cone: JSON parts lists), `model.apply` `steps`.
- **Missing or weak.**
  - A template is C++ code (`Template::generate`). An AI cannot write a new parametric template, only use ours or
    send a flat list of parts with fixed numbers. Parts lists have no parameters, no expressions ("leg height =
    seat height - 0.02"), no repeats, no conditions, no sub-recipes.
  - Two recipe forms (guided `Recipe` "okayguided 1" text and the parts JSON) do overlapping jobs.
  - No scatter-on-surface, no instancing by rule (only arrays), no L-system or space-colonisation growth.
- **Reference ideas.** Blender manual, Geometry Nodes (fields evaluated per element, node groups as reusable functions);
  Infinigen paper (Raistrick et al., *Infinite Photorealistic Worlds using Procedural Generation*, CVPR 2023: one
  hand-written generator per category, every random choice drawn from a seeded distribution); Prusinkiewicz and
  Lindenmayer, *The Algorithmic Beauty of Plants* (1990); Runions et al., *Modeling Trees with a Space Colonization
  Algorithm* (2007).

### 1.3 Organic sculpting and anatomy

- **Exists.** `Sculpt` (ten brushes, six falloffs, symmetry, mask, strokes along paths, dynamic detail; M-20, M-21
  Tested), `Multires` (M-19 Tested), `GuidedHuman` (lofted elliptical sections, about 7.5 heads tall, fingers, toes),
  `GuidedCharacters` (blocky human, robot, creature), the quality round's sculpt recipes (head, rock, stump; unmerged).
- **Missing or weak.**
  - Anatomy is a template of lofted sections. There is no base mesh with clean edge loops around eyes, mouth and joints,
    and no shape targets (morphs), so "older, heavier, longer legs" is a parameter on primitive sizes, not a blend of
    sculpted shapes.
  - Animals are one `creature` template (dog, horse). No general quadruped/bird/fish body plan.
  - No brushes for clay strips, snake hook, slide-relax along the surface, no stroke stabiliser, no "draw a stroke on
    a view" (strokes are 3D point lists).
- **Reference ideas.** MakeHuman's documentation (a single base mesh plus targets: vertex offsets mixed by macro
  sliders such as age, weight, muscle, height, proportions); Blender manual, Sculpt Mode brushes; drawing-course
  proportion rules (already used, in our own words).

### 1.4 Hard-surface and mechanical

- **Exists.** Bevel with segments and profile (M-22), crease and subdivision (M-18), panel lines, inset, push out,
  `Gear`, `Screw`, voxel boolean (M-5), vehicle templates.
- **Missing or weak.**
  - The boolean is voxel based (`Mesh::Boolean`): seams are blocky at cell size and flat faces stop being flat. This is
    the biggest blocker for hard surface: cutting a vent, a bolt hole or a window cleanly is not possible.
  - No chamfer/fillet that runs along an edge chain with a constant radius after a boolean; no weighted normals (the
    shading trick that makes low-poly hard surface look bevelled); no knife project, no inset of a boolean seam.
  - No mechanical parts library with parameters (bolts, hinges, pipes with elbows, springs, threads of a given pitch).
- **Reference ideas.** Manifold's README and wiki (guaranteed-manifold booleans as the design goal); Smith and Dodgson,
  *A topologically robust algorithm for Boolean operations on polyhedral shapes using approximate arithmetic* (CAD,
  2007); Zhou et al., *Mesh Arrangements for Solid Geometry* (SIGGRAPH 2016, the paper libigl's booleans document);
  Shewchuk, *Adaptive Precision Floating-Point Arithmetic and Fast Robust Geometric Predicates* (1997); CGAL user
  manual, Polygon Mesh Processing: corefinement; FreeCAD wiki (Pad, Pocket, Fillet, Chamfer as features).

### 1.5 Curves, splines, lofts, sweeps, surface reconstruction

- **Exists.** `Curve.hpp`: cubic Bezier, Catmull-Rom through points, parallel-transport frame, `CurvePipe`,
  `CurveSweep` (2D profile with linear end scale), `CurveRibbon`; `Mesh::Lathe`, `Mesh::SweepPath`, `Extrude`; the
  Curve Array modifier. Curves are not reachable as their own commands (only through shapes and the modifier).
- **Missing or weak.**
  - No NURBS or rational curves (no exact circles), no loft between several profiles, no sweep with twist or a scale
    curve, no revolve of a curve with angle limits as a command, no surface patch from four curves (Coons), no
    bevel-profile curves, no curve editing commands (insert point, fillet a corner, offset a curve).
  - No surface reconstruction from points (a scan or a point cloud), and no "skin" of a skeleton of spheres (ball
    skinning, useful for quick creatures).
- **Reference ideas.** Piegl and Tiller, *The NURBS Book* (2nd ed., 1997) for curve evaluation, knot insertion and
  skinning (lofting); Coons, *Surfaces for Computer-Aided Design of Space Forms* (MIT, 1967); Kazhdan et al., *Poisson
  Surface Reconstruction* (SGP 2006); Blender manual, Skin modifier (a mesh from a stick skeleton with radii).

### 1.6 Booleans, hollowing, bevel, subdivision

- **Exists.** Voxel boolean (M-5: a cube cut by a cube is closed, volume within 0.03); `hollow` (gives a thin surface
  thickness, like Solidify; it does not hollow a closed solid); bevel (edges, corners, profile); Catmull-Clark with
  semi-sharp creases to 4,000,000 triangles (M-18 Tested).
- **Missing or weak.**
  - Exact booleans that keep flat faces, UVs, slots and part ids (see 1.4).
  - Real hollowing of a solid: an inner wall at a set distance, with no self-crossing at thin places, plus drain holes.
  - Loop subdivision for triangle meshes, adaptive subdivision by screen size, subdivision that keeps UV borders
    pinned or smooth by choice (today seams double per level, which is right; the choice is missing).
- **Reference ideas.** As 1.4; Catmull and Clark (1978), DeRose, Kass and Truong, *Subdivision Surfaces in Character
  Animation* (SIGGRAPH 1998), OpenSubdiv's documentation pages on subdivision rules and boundary interpolation; Loop,
  *Smooth Subdivision Surfaces Based on Triangles* (MSc thesis, 1987); hollowing by offset of a signed distance field
  (Museth, *VDB: High-Resolution Sparse Volumes with Dynamic Topology*, ACM TOG 2013, for the sparse grid idea).

### 1.7 Constraints, symmetry, proportional controls

- **Exists.** Mirror op, sculpt symmetry, `model.compare` symmetric check, soft radius on `move_corners`, guided
  `constrain` rules (C++ code per template), `model.measure` with real-world ranges, `Arrange` (align, distribute).
- **Missing or weak.**
  - No declared constraints that are kept true while editing: "the legs stay on the floor", "the seat is 0.45 m high",
    "the handle is centred on the door", "these two holes are 0.2 m apart", "the left side mirrors the right".
  - No shape-keeping deformers: lattice/cage, Laplacian or as-rigid-as-possible edits (move one handle, the rest bends
    smoothly and keeps detail).
  - Proportions are judged after the fact (`model.measure as`), not driven.
- **Reference ideas.** FreeCAD wiki, Sketcher workbench (geometric and dimensional constraints, degrees of freedom);
  Sorkine et al., *Laplacian Surface Editing* (SGP 2004); Sorkine and Alexa, *As-Rigid-As-Possible Surface Modeling*
  (SGP 2007); Ju, Schaefer and Warren, *Mean Value Coordinates for Closed Triangular Meshes* (SIGGRAPH 2005); Blender
  manual, Lattice modifier and Proportional Editing.

### 1.8 Automatic topology repair and remeshing

- **Exists.** `model.repair` and op `repair` (weld, fill holes, face outward; MV-9 Tested), `fill_holes` (flat fill),
  `quad_remesh` (simplify then pair triangles; the quality round replaces the middle with isotropic remeshing after
  Botsch and Kobbelt), `voxel_remesh` (blocky), `simplify` (edge collapse), `model.check` (17 rows).
- **Missing or weak.**
  - No repair of self-crossing faces (found by MV-11, not fixed), no fix for non-manifold edges by splitting, no hole
    fill that follows the surface's bend (fill is flat), no "make watertight" via a volume for broken input.
  - Retopology does not follow flow lines (both versions say so): no cross field, so loops do not run around eyes, mouth
    or along a cylinder.
  - Voxel remesh is blocky (no smooth or sharp-feature surface from the volume).
- **Reference ideas.** Liepa, *Filling Holes in Meshes* (SGP 2003); Attene, *A lightweight approach to repairing
  digitized polygon meshes* (The Visual Computer, 2010); Botsch and Kobbelt, *A Remeshing Approach to Multiresolution
  Modeling* (SGP 2004); Jakob et al., *Instant Field-Aligned Meshes* (SIGGRAPH Asia 2015); Ju et al., *Dual Contouring of
  Hermite Data* (SIGGRAPH 2002); CGAL user manual, Polygon Mesh Processing (repair, autorefine, orientation); MeshLib
  documentation (fix self-intersections through a local volume rebuild).

### 1.9 UVs, procedural materials, texturing

- **Exists.** LSCM unwrap with automatic cuts, seams by angle, packing with even texel density, `uv_stretch` check
  (M-11, MV-6 Tested); `model.material` with 12 `proc:` textures (`Render/ProcTexture.hpp`, 256 px, tileable); slots
  and slot colours; `model.bake` normal, displacement, AO (M-13 Tested); `MaterialLibrary` colours.
- **Missing or weak.**
  - Seam placement is by angle and shortest paths, not by hidden places (under, behind, along hard edges) or by part.
  - Procedural materials are fixed pictures. There are no layered material recipes: a base, plus wear on convex edges
    (from curvature), dirt in cavities (from AO), a mask by height or by facing, decals, and their parameters.
  - No curvature or thickness bakes, no ID-map bake by part, no texture painting command, no texel density per part.
  - Packing is shelf-like; no rotation search, no per-part islands kept together.
- **Reference ideas.** Lévy et al., *Least Squares Conformal Maps* (SIGGRAPH 2002, used already); Sawhney and Crane,
  *Boundary First Flattening* (TOG 2017); Sheffer et al., *ABF++* (TOG 2005); Sander et al., *Texture Mapping Progressive
  Meshes* (SIGGRAPH 2001, chart packing); Perlin, *Improving Noise* (SIGGRAPH 2002); Worley, *A Cellular Texture Basis
  Function* (SIGGRAPH 1996); Blender manual, Shader nodes (Pointiness / curvature and AO as masks).

### 1.10 Auto rigging and skin weights

- **Exists.** `model.rig` (chain, humanoid fitted to the bounds, custom bones; weights by distance, checked; M-16
  Tested), `GuidedRig` (`BuildRiggedHuman`, `HumanoidSkeletonFor`, `CheckSkinWeights`), the skinned-mesh component, IK
  rigs elsewhere (`test_ik_rigs`).
- **Missing or weak.**
  - Distance weights bleed across close parts (inner thighs, fingers, arm against torso).
  - The humanoid fit reads bounds, not the shape (no joint placement from cross-sections or a skeleton of the mesh).
  - No quadruped, bird, vehicle (wheels, doors) or mechanical (hinge) rigs; no deformation test (bend a knee, measure
    volume loss and crossing faces); no corrective shapes.
- **Reference ideas.** Baran and Popović, *Automatic Rigging and Animation of 3D Characters* (SIGGRAPH 2007: skeleton
  embedding and heat-diffusion weights); Jacobson et al., *Bounded Biharmonic Weights* (SIGGRAPH 2011); Tagliasacchi et
  al., *Mean Curvature Skeletons* (SGP 2012); Kavan et al., *Skinning with Dual Quaternions* (I3D 2007) for the
  deformation test.

### 1.11 Non-destructive modifier stacks

- **Exists.** `Modifiers.hpp`: a stack on the Mesh Renderer, base mesh kept, rebuilt on change, Apply bakes one, cost per
  modifier, saved with the scene, editor UI (feature map 3.3). Nine types.
- **Missing or weak.** No `model.*` command reads or edits the stack (M-17 Incomplete). Boolean in the stack is the voxel
  one. Missing types: weld, smooth, remesh, shrink-wrap (project onto another object), lattice, hollow (real), weighted
  normals, UV project, triangulate, edge split, and "Recipe" (a recipe node as a modifier). No masking of a modifier by
  part or by a vertex weight.
- **Reference ideas.** Blender manual, Modifiers chapter (the stack idea, per-modifier masks by vertex group).

### 1.12 Reusable, composable recipes

- **Exists.** Guided `Recipe` (parameters, designs per slot, colours, path, detached parts, embedded user parts;
  serialised text; `Analyze` finds intact, edited, deleted parts; `Regenerate` keeps hand edits; user templates saved to
  files), `Randomise` (seed, strength), parts recipes (JSON), `model.apply` steps.
- **Missing or weak.** Recipes are not data an AI can write with parameters and expressions; no composition (a recipe
  using another as a part: a "table" using a "leg" recipe), no variants by seed for parts recipes, no stored recipe on
  the asset for parts recipes (only guided objects keep theirs), no diff of two recipes.
- **Reference ideas.** Infinigen paper (generators as composable functions of seeded parameters); Blender manual,
  Geometry Nodes groups and their inputs; FreeCAD wiki, the feature tree and its recompute.

### 1.13 Semantic parts and feature-level editing

- **Exists.** Guided parts have stable ids (`post/3`), slots and designs, and survive edits by `Analyze`;
  `model.measure` reports parts; `PickFaces` by "whole part" (a loose piece) or slot; `model.separate`.
- **Missing or weak.** `Mesh` has no part or feature id per face (`triSlot` is a material slot only). Once parts are
  joined, booleans, bevels or a weld, "the seat", "the front left leg" and "the bevel on the seat's front edge" are
  gone. No command says "make the backrest 5 cm taller" or "remove the armrests" without rebuilding the whole model.
- **Reference ideas.** FreeCAD wiki, *Topological naming problem*; Kripac, *A mechanism for persistently naming
  topological entities in history-based parametric solid models* (CAD, 1997); Shapira et al., *Consistent mesh
  partitioning and skeletonisation using the shape diameter function* (Visual Computer, 2008) for finding parts in a
  mesh that has none.

### 1.14 Automated inspection and correction

- **Exists.** `model.check` (17 rows, highDetail rows), `model.compare` (sizes, proportions, symmetry, outline IoU from a
  picture or text), `model.views` (text and PNG; picture look in the quality round), `model.measure` with real sizes for
  about 30 kinds, `model.repair` before/after, `viewport.screenshot` sides and compare.
- **Missing or weak.**
  - No overall quality score; no thin-wall, overhang or tiny-feature checks; no surface distance between two versions
    (Hausdorff) as a command; no check of shading problems (faceted where it should be smooth, smooth across a hard
    edge), of pivot placement, of texel density across parts, of LOD error.
  - No proportion rules per part ("a chair's seat depth 0.40 to 0.50 m", "a human's arm span about its height").
  - No automatic "fix and re-check" loop that picks the repair for each failing row.
- **Reference ideas.** Cignoni, Rocchini and Scopigno, *Metro: measuring error on simplified surfaces* (CGF 1998);
  Shapira et al. 2008 (thickness by shape diameter); CGAL manual, Polygon Mesh Processing (self-intersection tests).

### 1.15 MCP interface

- **Exists.** Every command is an MCP tool through the one Registry; resources (`okay://commands`), prompts; jobs with
  progress; `automation.batch` (atomic); tool groups for the chat. About 29 `model.*` tools.
- **Missing or weak.** No modeling prompt that teaches the recipe workflow; answers are long (every face page, every
  check row); no "do all of this and tell me only the score" call; no resource that returns a model's recipe or part
  tree; the full tool list is large for a client. Public Blender MCP servers mostly lean on running arbitrary Python
  (`execute_blender_code`); we keep typed, checked commands instead and add one recipe command that does the many steps
  inside the engine.
- **Reference ideas.** The MCP specification (tools, resources, prompts); the Blender lab MCP server's published tool
  list (`readme_tools.rst`) and the community servers' tool lists (`get_object_info` and similar), read as lists only.

## 2. Architecture to add (extending what exists)

Every piece below extends a named existing file or system; nothing is built beside it (rule 19d). New files are only
for new jobs. Names follow rule 19e (no "New", "V2").

### 2.1 Recipes as data: the guided Recipe grows a part graph

- **Extends:** `Modeling/Guided.hpp` / `Guided.cpp` (Recipe, Template, Registry, Analyze, Regenerate, Randomise) and
  the parts recipes in `editor/AutomationModelBuild.cpp`.
- **Change:** a Template may be *data*: a JSON part graph that the one generic `generate` function interprets. A part
  node has an id, a shape or op chain (any `ModelOps` row, any `model.shape` kind, any curve command), a placement
  that may name another part's anchor ("on top of `seat`, centred"), numbers that are expressions over parameters
  (`seat_h - 0.02`, `width / count`), repeats (`for i in 0..legs-1`), a condition (`if armrests`), and a sub-recipe use
  (`"use": "leg_turned", "with": {...}`). Seeds: `rand(lo, hi)` draws from the recipe's seed and the part's id, so one
  part's variation does not shift another's. The parts JSON table becomes data templates and its separate table is
  deleted (one form, not two).
- **Stored with the asset:** the recipe text rides on the object (as guided objects already do) and in `.okaymesh`.
- **Commands:** `model.recipe.make` (graph + parameters, one undo step, one job if long), `model.recipe.get` (the stored
  graph, short), `model.recipe.set` (change parameters or one node; `Regenerate` keeps hand edits), `model.recipe.save`
  / `list` (a project library of recipes), `model.recipe.vary` (n seeds, a contact sheet of outlines).
- **AI in few tokens:** one call with a 1-3 KB graph builds a whole chair with its features; one more call with
  `{"set": {"seat_h": 0.47}}` changes it. The answer is a summary (parts, sizes, check score), not geometry.

**Lane B decisions (2026-12-11).** Built as `Modeling/Recipe.hpp` (the data form of guided modeling) and
`editor/AutomationModelRecipe.cpp`. The parts JSON table is gone: its eight lists are built-in data recipes and
model.build is the same builder. A recipe does not re-write what a template makes: a template is a part node
(`"template": "furniture"`), as the built-in table set does. The duplicate builders `Mesh::Tree / House / Fence /
StreetLamp / Rock` against the guided templates were compared and NOT merged in this round: the Mesh ones are named
scene props rebuilt by name on load (scenes, Foliage, world.plant, renderer tests use them), so swapping their
geometry changes every saved scene that has one; the merge needs its own change with a picture check of those
scenes. Recipe parts are objects of their own under the model (not one joined mesh), so parts that touch do not count
as crossing faces and an edit leaves the other objects untouched; the recipe rides on the root object in the scene
(`modelrecipe`), not yet in `.okaymesh`. The expression language is UIVars' condition language, extended with
arithmetic and functions (no second evaluator).

### 2.2 Semantic parts and features on the mesh

- **Extends:** `Render/Mesh.hpp` (a per-triangle `triPart` beside `triSlot`, and a small part table: id, name, kind,
  parent, anchors), `Mesh`'s attribute guard so every op carries it, `ModelOps` (`ModelOpResult` already lists new
  triangles: they inherit the part of the face they came from), `MeshDescribe` (`PickFaces` by part, `SummariseMesh`
  lists parts), `.okaymesh` and the scene record.
- **Features:** each recipe node that changes faces (a bevel, a hole, a panel line) gets a feature id
  (`seat/front_bevel`). A feature stores its node, its inputs and the parts it touched, so it can be changed or removed
  by replaying from that node; parts the feature did not touch are reused (as `Analyze` already does for guided parts).
  Naming follows Kripac's idea: a face is named by the feature and the input that made it, never by its number.
- **Finding parts in meshes that have none** (imports, sculpts): segmentation by shape diameter and loose pieces, then
  the AI names them with `model.part.name`.
- **Commands:** `model.part.list`, `model.part.name`, `model.part.select` (faces of a part), `model.part.edit` (move,
  scale, replace design, delete one part), `model.feature.list`, `model.feature.set`, `model.feature.remove`.

### 2.3 Modifier stack as commands

- **Extends:** `Modeling/Modifiers.hpp` / `Modifiers.cpp` and the MeshModifiers component.
- **Change:** commands `model.modifier.list / add / set / move / toggle / apply / remove` (M-17). New types: Weld,
  Smooth, Remesh, Shrinkwrap, Lattice, Hollow (real, through 2.5), Weighted Normals, UV Project, Triangulate, Edge
  Split, Recipe. Each modifier may be limited to parts (2.2). The Boolean type switches to the exact boolean (2.4).
- **AI in few tokens:** `{"add": "bevel", "width": 0.01, "parts": ["seat"]}`; the stack is listed in one line per
  modifier with its cost.

### 2.4 Exact mesh booleans

- **Replaces in place:** the body of `Mesh::Boolean` (`Render/MeshModifiers.cpp`) and the `boolean` row. The voxel path
  is deleted once the exact one passes every test that the voxel one passes (rule 19d; `voxel_remesh` stays, it is a
  different job).
- **Method (published):** intersect the two meshes' triangles with a bounding-volume tree, cut both along the
  intersection curves with exact orientation predicates (Shewchuk 1997) so no decision is ever inconsistent, handle
  touching and coplanar faces with a symbolic rule rather than an epsilon (the approach of Smith and Dodgson 2007, which
  Manifold's documentation describes as its aim: always a manifold result), then classify each piece inside/outside by
  ray parity, or by generalised winding number for inputs that are not closed (Jacobson et al., *Robust Inside-Outside
  Segmentation using Generalized Winding Numbers*, SIGGRAPH 2013). Pieces keep their UVs, slots and part ids, and the
  cut faces take the cutter's part and slot.
- **New files:** `Modeling/Predicates.hpp` (our robust orientation tests), `Modeling/Boolean.cpp` (the cut and the
  classification). Our own code from the papers only.
- **Commands:** the `boolean` row gains `keep` (attributes), `cutter_part`; high level `model.cut` (`"cut": "cylinder
  r=0.01 through seat at [x,z]"`), `model.join`.

### 2.5 Volumes (signed distance fields) for organic shapes and hollowing

- **Extends:** `Mesh::VoxelRemesh` and the `voxel_remesh` row, which become a mode of one volume system.
- **New:** `Modeling/Volume.hpp/.cpp`: a sparse grid of distance values in blocks (the VDB paper's idea of a shallow
  tree of dense blocks, our own layout), distance primitives (sphere, capsule, rounded box, cone, torus, curve tube),
  smooth union, subtraction and blend with a radius, offset, mesh to distance (through the existing BVH), and a surface
  out with dual contouring (keeps sharp edges) or surface nets (smooth). Hollow = offset inward, subtract.
- **Commands:** op rows `sdf_build` (a list of primitives and blends, the whole shape in one call), `offset`,
  `hollow_solid` (wall thickness, drain holes), `remesh` mode `smooth`/`sharp`; high level `model.blob` (a creature,
  a rock, a cushion from 5-30 primitives in one call).
- **AI in few tokens:** a dog from 20 capsules and spheres with smooth blends in one call, then sculpt and retopology.

### 2.6 Curves and surfaces (NURBS-lite)

- **Extends:** `Modeling/Curve.hpp/.cpp` (Bezier, sweep, pipe, ribbon), `Mesh::Lathe`, `SweepPath`, the Curve Array
  modifier.
- **Add:** rational quadratic and cubic curves (exact arcs), curve ops (insert, fillet corner, offset, mirror), loft
  through N profiles (skinning after Piegl and Tiller), sweep with twist and a scale curve, revolve with limits, Coons
  patch from four curves, bevel profile curves for `bevel_edges`, ball skinning (a mesh from a stick skeleton with
  radii). Output is always our `Mesh` with UVs from the curve parameters and part ids.
- **Commands:** `model.curve.make` / `edit` (curves stored on the object, editable later), op rows `loft`, `sweep`,
  `revolve`, `patch`, `skin`.

### 2.7 Constraints and proportions

- **New:** `Modeling/Constraints.hpp/.cpp`: a small solver over part placements and recipe parameters (not vertices):
  distance, height above floor, on top of, centred on, aligned, symmetric about a plane, equal size, ratio (proportion),
  within a real-world range. Least squares with damping (Levenberg-Marquardt, a general method) and a report of what
  could not be met and the free directions left.
- **Shape-keeping deform:** `Modeling/Deform.hpp/.cpp`: lattice (trilinear), cage (mean value coordinates), Laplacian /
  ARAP handle edit. Rows `lattice`, `cage_deform`, `handle_move`.
- **Proportion tables:** `RealSizes` in `AutomationModelBuild.cpp` grows part-level rules (seat height, seat depth, arm
  span), written by hand from general knowledge as today (rule 19a: no outside tables).
- **Commands:** `model.constrain` (add, list, remove, solve), stored with the recipe; `model.measure` reports each.

### 2.8 Organic: base meshes, shape targets, creatures, plants

- **Extends:** `GuidedHuman.cpp`, `GuidedCharacters.cpp`, `GuidedEnvironment.cpp`, `Sculpt.cpp`, `Multires.cpp`.
- **Add:** our own quad base meshes (human, quadruped, bird, fish) built by a recipe (ball skinning + retopology), with
  edge loops at joints, eyes and mouth; shape targets (per-vertex offsets on the base) made by our own sculpt recipes and
  mixed by macro sliders (age, weight, muscle, height, head size), following MakeHuman's documented approach but with our
  own mesh and targets; body plans for animals (spine curve + limb chains + head); trees by space colonisation; clothing
  as offset shells with a thickness and a hem, fitted to the body's parts.
- **Commands:** `model.character.make` (body plan + sliders), `model.target.make / mix`, `model.plant.make`.

### 2.9 Rigging

- **Extends:** `GuidedRig.cpp`, `model.rig`.
- **Add:** joint placement from the mesh's curvature skeleton and cross-sections; heat-diffusion weights (Baran and
  Popović 2007) computed on our mesh Laplacian; rigs for quadrupeds, wheels, doors and hinges by part (2.2); a
  deformation test (bend each joint, measure volume change and crossing faces).
- **Commands:** `model.rig` `weights: "heat"`, `body: "quadruped"`, `model.rig.test`.

### 2.10 Procedural materials

- **Extends:** `Render/ProcTexture.hpp` (12 `proc:` textures), `model.material`, `Bake.cpp`.
- **Add:** a material recipe (JSON) of layers: base (a `proc:` texture or colour), masks from bakes (curvature, AO,
  height, facing, part id), noise (Perlin, cellular) and blend modes; baked to pictures in the model's UVs by the same
  deterministic software path; stored with the asset. New bakes: curvature, thickness, part-ID.
- **Commands:** `model.material` `layers`, `model.bake` `curvature|thickness|ids`, `model.uv.seams` (by part, hidden
  sides), `model.uv.density`.

### 2.11 Inspection score and the correction loop

- **Extends:** `MeshDescribe` (`CheckMesh`), `ModelViews`, `Measure`, `model.compare`, `model.repair`.
- **Add:** `model.inspect`: one call that runs the checks, measures proportions against the kind, renders the views
  (picture look), compares outlines with a reference if given, checks UVs, budgets, LODs, collision and pivot, and
  returns one score card (Section 3) in under 1 KB, with the worst three problems and the fix each suggests.
  `model.fix`: runs the suggested fixes (repair, re-unwrap, re-orient, re-pivot) and re-inspects.
  New check rows: `thin_walls`, `tiny_features`, `shading_breaks`, `pivot`, `texel_density`, `lod_error`,
  `floating_parts` (already in measure), `surface_distance` (Metro-style, between two versions).

### 2.12 MCP surface

- **Extends:** the Registry and `Mcp.cpp` (Core lane owns `Mcp.cpp`; the Modeling lane only adds commands, a prompt and a
  resource through the existing APIs).
- **Add:** a `modeling` prompt (block out with a recipe, inspect, fix the worst row, repeat), resources
  `okay://model/<object>/recipe` and `/parts`, a `brief` option on every `model.*` answer (counts and the score only),
  and `model.recipe.make` as the one big call. Measure tokens: the benchmark (3) records calls and answer bytes per
  model.

## 3. Benchmark suite

**Home:** `tests/test_model_benchmark.cpp` with its recipes in `tests/model_bench/*.json` (recipes only, no meshes, no
pictures: rule 4b). It runs the real commands through the automation test driver (`automation_modeling_driver.hpp`)
on the editor host, headless.

**Categories and models (5 each, 45 in all).**

| Category | Models |
|---|---|
| Humans | adult standing, child, heavy adult, elderly, armoured soldier (with clothing) |
| Animals | dog, horse, cat, bird (perched), fish |
| Vehicles | sedan, pickup, bicycle, bus, small aircraft |
| Furniture | dining chair, armchair, desk with drawers, bookshelf, bed |
| Buildings | cottage, two-storey townhouse, shed, shop front, stone tower |
| Machinery | desk fan, gear box, wheelbarrow, lathe-like machine tool, robot arm |
| Vegetation | oak, pine, palm, bush, potted plant |
| Clothing | t-shirt, trousers, jacket, boots, hat (each fitted to the benchmark adult) |
| Unfamiliar | five objects with no template, given only as a written spec with sizes: a sewing machine, a harp, a wind turbine, a telescope on a tripod, a park bench with a lamp |

**How each is built.** Only through commands: a recipe graph (2.1) plus `model.apply` steps, sculpt strokes,
`model.material`, `model.rig`, `model.to_game_ready`. No vertex lists in the recipe files. The unfamiliar five must be
built from low-level recipe nodes, so they test the system and not our templates. Each file records its command
count; the test records answer bytes.

**Scoring (each 0..1; a model passes when every hard gate passes and the weighted score is at least 0.75).**

| Measure | How | Hard gate |
|---|---|---|
| Geometry integrity | `model.check` rows: open edges (unless the kind allows), shared edges, inside-out, self-intersections, zero-area, spikes | no failing row |
| Proportions | `model.measure as <kind>` overall and per part (seat height, wheel size against body length, head to height ratio ...) against hand-written real ranges | every stated range met |
| Topology | quad share (deforming models at least 0.90), mean smallest corner (quads at least 70 degrees), slivers at most 1%, poles away from joints | for rigged models only |
| Silhouette | three outlines (front, side, top) against our own hand-typed reference outlines per model (`SilhouetteFromText`), IoU | each at least 0.80 |
| Appearance | picture-look views: no faceting where smooth is wanted (brightness step between neighbours), baked normal map read back closer to the high model than without it, material slots per part as the recipe says | none |
| Materials and UVs | `uv_stretch` failing faces at most 2%; texel density spread (coefficient of variation) at most 0.25; every slot has a material | UVs present |
| Game readiness | triangle budget per category (for example prop 5k, character 15k, vehicle 20k, building 30k); 3+ LODs with outline IoU at least 0.95 / 0.90 / 0.80; collision volume over the model at most 25% extra; pivot at the foot centre; size in metres | budget and LOD count |
| Deformation (rigged) | `model.rig.test`: each joint bent 90 degrees, volume change at most 10%, no new crossing faces in the bent region | yes |
| Editability | change one recipe parameter or feature; faces outside its parts unchanged (share at least 0.95) | yes |
| Cost | commands per model at most 20; answer bytes at most 40 KB | reported, not gated at first |

A model's score card is printed by the test. A tracker row for a capability turns Tested only when the benchmark models
that use it pass. Honest limit: numbers cannot judge "looks professional" fully. Pictures of each model are saved with
`OKAY_SHOT_DIR` (never in the repo) for the owner to look at, and the first run records today's scores as the baseline
so later work is measured against it.

## 4. Build plan: six lanes

The shared tables (`ModelOps.cpp` rows, `AutomationModeling.cpp` commands, `Mesh.hpp`) would make every lane conflict.
So step 0 comes first, done by the main session in one small PR:

**Step 0 (main session, first).** Merge the quality round (`claude/automation-modeling-3`) and PR #1730. Then let
`ModelOps()` gather its rows from per-area functions (`GeometryRows()`, `CurveRows()`, ... each in its lane's own
`ModelOpsRows<Area>.cpp`) and let modeling commands register from per-area editor files, with no behaviour change and
the same registry snapshot. Add `triPart` to `Mesh` (2.2) in the same PR, since every lane must carry it.

| Lane | Owns (files) | Order of work | Tests | Tracker rows |
|---|---|---|---|---|
| A. Geometry kernel | `Modeling/Predicates.hpp`, `Modeling/Boolean.cpp`, `Modeling/Volume.hpp/.cpp`, `Render/MeshModifiers.cpp` (Boolean body), `Remesh.cpp`, `ModelOpsRowsGeometry.cpp` | 1 exact boolean (replace voxel); 2 volume + dual contouring; 3 hollow_solid, offset, smooth remesh; 4 repair of self-crossings and curved hole fill; 5 flow-aligned retopology | `test_model_boolean.cpp` (coplanar, touching, nested, open inputs, attributes kept), `test_model_volume.cpp` | M-27, M-28, M-29, M-30, M-31 |
| B. Recipes, parts, modifiers | `Guided.hpp/.cpp`, `editor/AutomationModelBuild.cpp`, `editor/AutomationModelRecipe.cpp` (new), `Modifiers.hpp/.cpp`, `MeshDescribe` part picking | 1 data templates (part graph, expressions, repeats, sub-recipes, seeds); fold the parts JSON table into it; 2 part and feature commands; 3 modifier commands and new types | `test_model_recipe.cpp` (deterministic, one-part change leaves others, recipe saved and reloaded), `test_modifiers.cpp` | M-17, M-32, M-33, M-34, M-35 |
| C. Curves, constraints, deform | `Curve.hpp/.cpp`, `Modeling/Constraints.hpp/.cpp`, `Modeling/Deform.hpp/.cpp`, `ModelOpsRowsCurves.cpp`, `editor/AutomationModelCurves.cpp` | 1 curve commands, loft, sweep with twist/scale, revolve; 2 rational arcs, Coons patch, skin; 3 constraint solver on recipe parameters; 4 lattice, cage, ARAP handle | `test_curve_formulas.cpp` (exact arc radius, loft through profiles), `test_model_constraints.cpp` | M-36, M-37, M-38, M-39 |
| D. Organic and rigging | `GuidedHuman.cpp`, `GuidedCharacters.cpp`, `GuidedEnvironment.cpp`, `GuidedRig.cpp`, `Modeling/Morph.hpp/.cpp` (new) | 1 heat weights and rig test; 2 base meshes by recipe; 3 shape targets and sliders; 4 quadruped/bird/fish plans; 5 space-colonisation trees; 6 fitted clothing | `test_guided_characters.cpp`, `test_rig_sweep.cpp` extended, `test_model_morph.cpp` | M-40, M-41, M-42, M-43, M-44 |
| E. Surface look | `UVUnwrap.cpp`, `Bake.cpp`, `Render/ProcTexture.hpp`, `editor/AutomationModelMaterial.cpp` (split from `AutomationModeling.cpp` at step 0) | 1 seams by part and hidden side; 2 curvature, thickness, ID bakes; 3 layered material recipes; 4 better packing, density per part | `test_uv.cpp`, `test_model_material.cpp` | M-45, M-46, M-47 |
| F. Inspection, benchmark, MCP | `MeshDescribe.cpp` check rows, `ModelViews.cpp`, `Measure.cpp`, `tests/test_model_benchmark.cpp`, `tests/model_bench/`, `editor/AutomationModelInspect.cpp` | 1 benchmark harness and today's baseline (first, before other lanes land); 2 `model.inspect` score card; 3 new check rows; 4 `model.fix`; 5 modeling prompt, recipe resource, `brief` answers | the benchmark itself, `test_mesh_describe.cpp` | MV-14 to MV-20 |

**What to do first:** step 0, then lane F step 1 (the baseline score of all 45 models with today's tools, so every lane
is measured), and lanes A1 (exact boolean) and B1 (recipe graph) in parallel, since most benchmark models need both.
Each lane is a single PR at a time (rule 9) and runs `precheck.sh --build --tests`.

Rule 2b: the modeling paths have no stated speed target, but "no change may make a measured path slower" holds: the
benchmark records build time per model, and the existing timings (M-18 subdivision, M-20 strokes, M-23 recipe) are kept
as limits.

## 5. IP notes (rule 19a)

Only public documentation, manuals, READMEs and papers were used, and only for ideas. No source file of any project
named below was opened. For this note I read Manifold's GitHub README (its stated goal, guaranteed-manifold output; licence
Apache-2.0) and the published tool names of the Blender lab MCP server and community Blender MCP servers (search results
only). Everything else is from the papers and manuals named in section 1, from general knowledge of them.

| Reference | What we take (ideas only) | Concern |
|---|---|---|
| Blender (GPL) manual | names of common operations as ideas (modifier stack, geometry-node fields, skin, lattice) | Our names stay our own (rule 19g); none found |
| dcc-mcp-blender, blender-mcp-server (and the Blender lab server) | the lesson that a code-running tool is what they rely on; we keep typed commands | none found |
| Infinigen (paper) | seeded per-category generators, composition | none found |
| MakeHuman (docs) | base mesh plus mixed targets and macro sliders | its mesh, targets and anthropometric data are NOT used (rule 19a: data); none found |
| FreeCAD (wiki) | feature tree, sketch constraints, topological naming problem | none found |
| Manifold (README) | guaranteed-manifold booleans as the goal; method from Smith and Dodgson 2007 | none found |
| libigl (tutorial) | mesh arrangements, winding numbers, heat/biharmonic weights as papers | none found |
| OpenSubdiv (docs) | subdivision and crease rules as documented; semi-sharp creases (DeRose et al. 1998) | Pixar held a patent on semi-sharp creases (filed 1997); it is understood to have expired, not checked by a lawyer. Already implemented (M-18) |
| OpenVDB (paper) | sparse block grid idea | "VDB" is a name tied to that project: do not call our format VDB. None other found |
| MeshLib (docs) | local volume rebuild to fix self-crossings | none found |
| CGAL (manual) | corefinement, hole filling, isotropic remeshing as concepts | none found |
| Marching cubes (1987) | not proposed; dual contouring and surface nets instead | its patent expired in 2005; none found |
| Poisson reconstruction (2006) | idea for surface from points | none found, not checked by a lawyer |
| Baran and Popović 2007 heat weights | weights method | none found, not checked by a lawyer |
| Geodesic voxel binding (Dionne and de Lasa, 2013) | **not used** | possibly patented by its owner company; avoided on purpose |
| Mesh simplification (Garland and Heckbert 1997; Hoppe's progressive meshes) | existing simplifier is ours | Hoppe's progressive-mesh patents are understood to have expired; none found |

Trademarks: Blender, Infinigen, MakeHuman, FreeCAD, Manifold, libigl, OpenSubdiv, OpenVDB, MeshLib and CGAL are named
only in this internal record, never in shipped names, labels or commands. Real-world sizes stay general knowledge typed
by hand. Nothing in this plan adds a third-party library, data table or tool.
