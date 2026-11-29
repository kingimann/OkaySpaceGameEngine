# Plain part names

> **What this is:** how the editor names parts (components) and their settings in plain words, where the words live,
> how to change them, the checks that guard them, and the full list of parts with their old names.
>
> **Status:** built on branch `claude/component-names-1`, tested headless on Linux; not yet seen in a window or on Windows.
>
> **Last checked:** 2026-11-29.

Owner request (2026-11-29): name things by what they do, in everyday words, without losing accuracy (CLAUDE.md rule
19f). The owner's chosen editor words are in [the redesign note](../design/editor_redesign.md) section 2: Object,
Objects, Object Settings, Part, Object Template, Position, Rotation & Size, Files, Export Game, Messages, Fixed Object.

## What changes and what does not

Only the words people read change. These stay exactly as they were, because games and saved scenes depend on them:

- C++ class names (`Rigidbody3D`), the type names written in `.okayscene`, `.okayprefab` and project files, and the
  script names (OkayScript, Lua, JavaScript, C#, Visual Script).
- What each part does.

Every old shown name is kept as an "also called" name: the Add Part search finds a part by its old name, and the
header tooltip lists the old names and the technical name.

## Where the words live

One table: `engine/src/Scene/DisplayNamesTable.cpp` (plain text rows, one block per part), read by
`okay/Scene/DisplayNames.hpp`. Nothing else keeps a list of shown names. A row looks like this:

```
part Rigidbody3D = Physics Body
in: Physics
about: Moves this object by physics: gravity, pushes and hits. It can also be moved only by scripts, or never.
example: Use it to make a ball bounce down the stairs.
also: Rigidbody | Rigidbody3D | Rigidbody 3D | Rigid Body
basic: bodyType mass gravityScale bounciness friction
field gravityScale: Gravity Strength | 1 is normal gravity, 0 floats, 2 falls twice as hard.
```

- `part` the type name (the key, never changes) and the plain name.
- `in` the Add Part group (14 groups, listed at the top of the table).
- `about` one sentence, at most 20 words; `example` starts with "Use it" (or "The engine" for a part the engine adds).
- `also` old shown names and technical names, for search and the tooltip.
- `basic` the settings shown without opening Advanced (at most 6).
- `field` a setting's plain label and tooltip.
- `row` a second Add Part entry that adds the same part ready-made.
- `word` rows at the top are the editor's own words (Part, Add Part, Object Settings, Object Template ...).

`PropertyRegistry::Register` copies the field words into each registration (label, tooltip, Basic = `Simple` level),
so everything that reads the registry sees them. Scene files never store labels, so saved files do not change.

## What the editor shows

- **Part headers** in the Inspector show the plain name; the tooltip gives the description, the example, the technical
  name and the old names (`oked::PartHeaderTitle`, which asks `displaynames::HeaderTitle`). A header that says
  something about this object keeps it: "Script (Door)" stays "Script (Door)", a named action list shows its name, and
  "Hit reaction (upper body)" stays as written. The transform section reads **Position, Rotation & Size**.
- **Add Part** (was Add Component) lists the 14 groups plus Recent; each row shows the plain name with the description
  as its tooltip. Search matches every typed word against the plain name, the old names, the type name and the group:
  "rigidbody" finds Physics Body.
- **Settings**: Basic settings come first; the rest sit in an **Advanced** section that starts closed and is remembered
  per part type (saved as `advopen.<Type>` lines in the editor settings file). A part with a hand-written panel and
  Basic settings in the table shows those Basic settings, then its whole panel under "Advanced (all settings)".
- **Show technical names** (next to Lock Inspector, saved as `technicalnames`) shows the engine's own names in headers,
  field labels and Add Part.

## Changing or adding a name

1. Read what the part does in its header and source first. A plain word that would be wrong keeps the accurate word and
   explains it in the tooltip.
2. Edit or add the row in `DisplayNamesTable.cpp`. Put the old name in `also`.
3. Run `test_display_names` (below). It fails on a missing row, a too-long description, a name used by two parts, a
   field word for a setting that does not exist, an Add Part row or an Inspector header with no row.
4. `test_display_names --table` prints the list at the end of this page; paste it here.

## Checks

`tests/test_display_names.cpp` (ctest `display_names`):

- the table is sound (`CheckTable`): names, groups, short descriptions, no name used by two parts;
- every registered part has a plain name, group and description (173 of 173 registered in the test program);
- every Add Part row in the editor sources resolves to a row and adds the type the row says (248 of 250 rows; the
  other two are "New Script..." and "New Visual Script", which are not parts);
- every literal part header in `editor/main.cpp` resolves (193 of 193), and `HeaderTitle` keeps script names and
  situation headers;
- every Basic setting is registered, is Simple and has a tooltip;
- search finds parts by new and old names;
- every `.okayscene` and `.okayprefab` in `examples/` and `tests/` (120 files) saves the same with and without the
  words. Objects a file saved without an id get a fresh random id on every load, so ids are compared by order of first
  appearance; everything else is compared byte for byte.

A one-off check on 2026-11-29 also loaded and re-saved the same 120 files, and built and saved all 22 scene templates
(and loaded and re-saved those again), once with a program built from this branch and once with one built from
`origin/main`: every output was identical (with fresh ids numbered as above).

Of the 261 component classes in the engine, 250 have a row. The 11 without one are not shown as a part in the
Inspector: abstract bases (`Collider2D`, `Collider3D`, `PolyShapeCollider2D`, `StatComponent`, `UIHudBase`,
`InventoryInteractable`, the base of Chest and Crafting Station), pieces the engine makes and never saves or shows
(`UIToastItem`, `PieceLife`, `WeatherRig`), the test-only `EventProbe`, and `SteamManager` (an optional outside-SDK
hook that stays off and is not extended, CLAUDE.md rule 19a).

## Not done yet

- The editor was not run in a window for this change, and nothing was tried on Windows.
- Panel titles, menus and the Hierarchy still use the old words (Inspector, Hierarchy, GameObject, Prefab); the
  `word` rows hold the new words for the menus step of the redesign.
- 146 Advanced settings still have only their registry tooltip, or none.

## All parts

| Group | Shown name | Technical name | Also called | Settings (Basic) |
|---|---|---|---|---|
| Shapes & Looks | Picture | `SpriteRenderer` | Sprite Renderer, Sprite | 11 (4) |
| Shapes & Looks | 3D Look | `MeshRenderer` | Mesh Renderer, Mesh Renderer (3D), Mesh, Look | 40 (5) |
| Shapes & Looks | Text | `TextRenderer` | Text, Text Renderer | 32 (5) |
| Shapes & Looks | Shape Changers | `MeshModifiers` | Modifiers, Modifiers (non-destructive) | 0 (0) |
| Shapes & Looks | Line | `LineRenderer` | Line Renderer | 0 (0) |
| Shapes & Looks | Sticker | `Decal` | Decal Projector | 0 (0) |
| Shapes & Looks | Hanging Rope | `Cable` | Cable (rope with sag) | 0 (0) |
| Lights & Camera | Torch | `Flashlight` |  | 6 (4) |
| Lights & Camera | Light | `Light` | Directional Light, Point Light, Spot Light, Light source | 22 (5) |
| Lights & Camera | Camera | `Camera` | Main Camera | 29 (4) |
| Lights & Camera | Follow Camera | `CameraFollow` | Camera Follow | 3 (3) |
| Lights & Camera | Camera Shot | `VirtualCamera` | Virtual Camera, Camera Rig | 36 (5) |
| Lights & Camera | Camera Director | `CinemachineBrain` | Camera Brain, Camera Director (brain) | 3 (2) |
| Lights & Camera | Camera Room | `CameraRoom` | Camera Room | 1 (1) |
| Lights & Camera | Camera Zone | `CameraZone` | Camera Zone | 8 (3) |
| Lights & Camera | Rail Track | `DollyPath` | Dolly Path | 0 (0) |
| Lights & Camera | Rail Rider | `DollyCart` | Dolly Cart | 0 (0) |
| Physics | Physics Body | `Rigidbody3D` | Rigidbody, Rigidbody 3D, Rigid Body | 20 (5) |
| Physics | Physics Body 2D | `Rigidbody2D` | Rigidbody 2D, Rigid Body 2D | 14 (5) |
| Physics | Collision Box | `BoxCollider3D` | Box Collider 3D, Box Collider | 12 (3) |
| Physics | Collision Ball | `SphereCollider3D` | Sphere Collider 3D, Sphere Collider | 12 (3) |
| Physics | Collision Capsule | `CapsuleCollider3D` | Capsule Collider 3D, Capsule Collider | 14 (3) |
| Physics | Collision Cylinder | `CylinderCollider3D` | Cylinder Collider 3D, Cylinder Collider | 14 (3) |
| Physics | Collision Cone | `ConeCollider3D` | Cone Collider 3D, Cone Collider | 14 (3) |
| Physics | Collision Wrap | `ConvexHullCollider3D` | Convex Hull Collider 3D, Convex Collider | 12 (2) |
| Physics | Collision Floor | `PlaneCollider3D` | Plane Collider 3D, Plane Collider | 11 (2) |
| Physics | Collision Group | `CompoundCollider3D` | Compound Collider 3D, Compound Collider | 12 (2) |
| Physics | Collision Hills | `HeightfieldCollider3D` | Heightfield Collider 3D, Heightfield Collider | 17 (3) |
| Physics | Collision Model | `MeshCollider3D` | Mesh Collider 3D, Mesh Collider | 12 (2) |
| Physics | Collision Box 2D | `BoxCollider2D` | Box Collider 2D | 12 (4) |
| Physics | Collision Circle 2D | `CircleCollider2D` | Circle Collider 2D | 12 (4) |
| Physics | Collision Capsule 2D | `CapsuleCollider2D` | Capsule Collider 2D | 13 (3) |
| Physics | Collision Line 2D | `EdgeCollider2D` | Edge Collider 2D | 12 (2) |
| Physics | Collision Outline 2D | `PolygonCollider2D` | Polygon Collider 2D | 10 (2) |
| Physics | Collision Group 2D | `CompositeCollider2D` | Composite Collider 2D | 11 (2) |
| Physics | Collision Tiles 2D | `TilemapCollider2D` | Tilemap Collider 2D | 0 (0) |
| Physics | Connector | `Joint3D` | Joint 3D, Joint, Hinge, Spring | 26 (4) |
| Physics | Connector 2D | `Joint2D` | Joint 2D | 15 (4) |
| Physics | Floats on Water | `Buoyancy` | Buoyancy (floats on Water) | 18 (3) |
| Physics | Pushed by Wind | `WindDrag` | Wind Drag, Wind Drag (the wind pushes it) | 4 (2) |
| Physics | Surface Material | `PhysicsSurface` | Physics Surface, Physics Material | 3 (2) |
| Physics | Conveyor Belt | `ConveyorBelt` | Conveyor | 5 (2) |
| Physics | Push or Pull Field | `ForceField` | Force Field, Attractor, Repulsor | 7 (3) |
| Physics | Gravity Area | `GravityZone` | Gravity Zone | 3 (2) |
| Physics | Turning Platform | `Turntable` |  | 3 (2) |
| Physics | Moving Platform | `MovingPlatform` | Moving Platform, Elevator, Lift | 8 (4) |
| Physics | Explosion | `Explosion` | Blast | 8 (4) |
| Physics | Breakable Box | `Breakable` |  | 4 (2) |
| Physics | Smashable Blocks | `Destructible` |  | 14 (4) |
| Characters & Movement | Ready-Made Character | `Character` | Humanoid | 0 (0) |
| Characters & Movement | First Person Hands | `FirstPersonHands` | Viewmodel | 0 (0) |
| Characters & Movement | Player Movement | `PlayerController` | Player Controller, Character Controller | 1 (0) |
| Characters & Movement | Player View Switch | `PlayerView` | Player View | 11 (3) |
| Characters & Movement | First Person Movement | `FirstPersonController` | First Person Controller, FPS Controller | 13 (0) |
| Characters & Movement | Third Person Movement | `ThirdPersonController` | Third Person Controller | 12 (0) |
| Characters & Movement | 2D Movement | `CharacterController2D` | Character Controller 2D | 22 (4) |
| Characters & Movement | Simple 3D Movement | `CharacterController3D` | Character Controller 3D | 10 (4) |
| Characters & Movement | Top-Down Movement | `TopDownController` | Top Down Controller, Top Down Controller (3D) | 16 (4) |
| Characters & Movement | Top-Down Movement 2D | `TopDownController2D` | Top Down Controller 2D | 25 (3) |
| Characters & Movement | Flying Camera Movement | `FreeRoamController` | Free Roam Controller, Free Roam (Fly) Controller, Fly Camera | 14 (3) |
| Characters & Movement | Click to Move | `ClickToMoveController` | Click To Move Controller | 33 (4) |
| Characters & Movement | Over-the-Shoulder Shooter | `ThirdPersonShooterController` | Third Person Shooter Controller | 46 (4) |
| Characters & Movement | Top-Down Shooter | `TopDownShooterController` | Top Down Shooter Controller, Top Down Shooter Controller (3D) | 50 (5) |
| Characters & Movement | Side-On 3D Platformer | `Platformer25DController` | 2.5D Platformer Controller, 2.5D Controller | 57 (5) |
| Characters & Movement | Computer Character | `NPCController` | NPC Controller, NPC | 0 (0) |
| Characters & Movement | Follow 2D | `FollowTarget2D` | Follow Target 2D | 3 (3) |
| Characters & Movement | Keep Moving | `Mover` |  | 2 (2) |
| Characters & Movement | Keep Spinning | `Spinner` |  | 2 (2) |
| Characters & Movement | Seat | `Seat` | Chair | 0 (0) |
| Characters & Movement | Car | `VehicleController` | Vehicle Controller, Vehicle Controller (Car) | 96 (4) |
| Characters & Movement | Car 2D | `VehicleController2D` | Vehicle Controller 2D | 10 (4) |
| Characters & Movement | Driver's Seat | `VehicleSeat` | Vehicle Seat, Vehicle Seat (get in and drive) | 6 (3) |
| Characters & Movement | Boat | `BoatController` | Boat Controller, Boat Controller (floats and drives on water) | 14 (4) |
| Characters & Movement | Walkable Area | `NavMeshSurface` | Nav Mesh Surface, NavMesh, Navigation Mesh | 13 (4) |
| Characters & Movement | Walker | `NavMeshAgent` | Nav Mesh Agent, Agent | 15 (4) |
| Characters & Movement | Walk-Around Obstacle | `NavMeshObstacle` | Nav Mesh Obstacle | 9 (3) |
| Characters & Movement | Walk Cost Marker | `NavMeshModifier` | Nav Mesh Modifier | 2 (2) |
| Characters & Movement | Walk Shortcut | `NavMeshLink` | Nav Mesh Link, Off Mesh Link | 8 (4) |
| Characters & Movement | Grid Walker 2D | `GridPathAgent2D` | Grid Path Agent 2D, Grid Path Agent (2D), Grid Path Agent | 7 (3) |
| Characters & Movement | Grid Ground Costs | `GridCostLayer` | Grid Movement Costs | 4 (4) |
| Characters & Movement | Grid Blocker 2D | `GridObstacle2D` | Grid Obstacle 2D, Grid Obstacle (2D), Grid Obstacle | 4 (3) |
| Characters & Movement | Character Brain | `BehaviorTreeRunner` | Behavior Tree Runner, Behavior Tree, AI | 0 (0) |
| Characters & Movement | Path Follower | `SplineFollower` | Spline Follower | 0 (0) |
| Characters & Movement | Player Controls | `LocalPlayerInput` | Player Input, Player Input (a local player: device, control scheme, action maps) | 6 (3) |
| Animation | Flipbook Animation | `SpriteAnimator` | Sprite Animator | 0 (0) |
| Animation | Bendable Model | `SkinnedMesh` | Skinned Mesh | 0 (0) |
| Animation | Face and Shape Sliders | `BlendShapes` | Blend Shapes, Morph Targets | 0 (0) |
| Animation | Animation States | `AnimStateMachine` | Animator (states + transitions), State Machine, Animation Graph | 0 (0) |
| Animation | Clip Player | `Animator` | Clip Player (keyframes), Keyframe Animator, Animator (keyframes) | 0 (0) |
| Animation | Model Animation Player | `ModelAnimator` | Model Animator | 0 (0) |
| Animation | Point at Target | `AimIK` | Aim IK, Aim IK (point a bone at a target) | 0 (0) |
| Animation | Reach Target | `IKTarget` | IK Target | 0 (0) |
| Animation | Aim Pose | `AimOffset` | Aim Offset | 0 (0) |
| Animation | Pose Saver | `PoseCapture` | Pose Capture | 0 (0) |
| Animation | Look At | `LookAtIK` | Look-At IK, Look At IK, Head Look | 0 (0) |
| Animation | Feet on Ground | `FootIK` | Foot IK, Foot Placement | 0 (0) |
| Animation | Use Built-In Animations | `HumanoidRetarget` | Humanoid Retarget, Retarget | 0 (0) |
| Animation | Arm or Leg Reach | `LimbIK` | Limb IK, Two Bone IK | 0 (0) |
| Animation | Tail or Tentacle Reach | `ChainIK` | Chain IK | 0 (0) |
| Animation | Hands on Ledge | `LedgeHandsIK` | Ledge Hands IK | 5 (3) |
| Animation | Whole Body Pose | `FullBodyIK` | Full Body IK | 0 (0) |
| Animation | Hold With Hands | `ProceduralObjectHolding` | Procedural Object Holding | 0 (0) |
| Animation | Floppy Body | `Ragdoll` | Active Ragdoll | 27 (4) |
| Animation | Simple Motion | `TweenAnimation` | Tween Animation, Tween | 0 (0) |
| Animation | Cutscene Player | `SequencePlayer` | Sequence Player, Sequence Player (cutscene), Timeline | 0 (0) |
| Animation | Move With Animation | `RootMotion` | Root Motion, Apply Root Motion | 0 (0) |
| Sound | Sound Player | `AudioSource` | Audio Source, Sound Source | 20 (5) |
| Sound | Music Player | `MusicPlayer` | Music Player | 6 (4) |
| Sound | Wind Sound | `WindAmbience` | Wind Sound | 4 (2) |
| Effects & Weather | Particle Effect | `ParticleSystem` | Particle System, Particles, Emitter | 52 (6) |
| Effects & Weather | Trail | `TrailRenderer` | Trail Renderer | 0 (0) |
| Effects & Weather | Debris Shower | `DebrisEmitter` | Debris Emitter | 12 (3) |
| Effects & Weather | Wind Area | `WindZone` | Wind Zone, Wind | 18 (4) |
| Effects & Weather | Sways in Wind | `WindSway` | Wind Sway | 9 (3) |
| Effects & Weather | Day and Night | `DayNightCycle` | Day / Night Cycle, Time of Day | 15 (3) |
| World & Terrain | Shape Along a Path | `SplineMesh` | Spline Mesh | 0 (0) |
| World & Terrain | Plant Painter | `Foliage` | Foliage (paint plants) | 0 (0) |
| World & Terrain | Curved Path | `Spline` | Curve, Path | 0 (0) |
| World & Terrain | Place Along a Path | `SplineInstancer` | Spline Instancer | 0 (0) |
| World & Terrain | Water | `Water` | Ocean, Lake | 39 (4) |
| World & Terrain | Landscape | `Terrain` | Landscape | 0 (0) |
| World & Terrain | Landscape Digger | `TerrainDigger` | Terrain Digger | 0 (0) |
| World & Terrain | Block World | `VoxelTerrain` | Voxel Terrain, Voxel Terrain (diggable) | 0 (0) |
| World & Terrain | Block World Digger | `VoxelDigger` | Voxel Digger | 0 (0) |
| World & Terrain | Big World Loader | `WorldStreamer` | World Streamer, World Streamer (partition), World Partition, Streaming | 0 (0) |
| World & Terrain | Tile Map | `Tilemap` | Tile Map | 0 (0) |
| World & Terrain | Dug-Up Chunk | `VoxelDebris` | Voxel Debris | 0 (0) |
| Screen & Menus (UI) | Screen Motion | `UIAnimation` | UI Animation | 0 (0) |
| Screen & Menus (UI) | Screen | `Canvas` | UI Canvas | 12 (4) |
| Screen & Menus (UI) | Box | `UIPanel` | UI Panel, Panel | 21 (4) |
| Screen & Menus (UI) | Button | `UIButton` | UI Button | 40 (5) |
| Screen & Menus (UI) | Screen Picture | `UIImage` | UI Image, Image | 21 (4) |
| Screen & Menus (UI) | Scrolling Picture | `UIRawImage` | UI Raw Image, UI Raw Image (tile / scroll a texture) | 10 (4) |
| Screen & Menus (UI) | Slider | `UISlider` | UI Slider | 23 (5) |
| Screen & Menus (UI) | Two-Handle Slider | `UIRangeSlider` | UI Range Slider, UI Range Slider (two handles) | 16 (4) |
| Screen & Menus (UI) | Tick Box | `UIToggle` | UI Toggle, Checkbox, Toggle | 14 (4) |
| Screen & Menus (UI) | Bar | `UIProgressBar` | UI Progress Bar, Progress Bar, Health Bar | 21 (5) |
| Screen & Menus (UI) | Ring Bar | `UIRadialProgress` | UI Radial Progress | 13 (3) |
| Screen & Menus (UI) | Text Box | `UIInputField` | UI Input Field, Input Field, Text Field | 13 (4) |
| Screen & Menus (UI) | Number Picker | `UIStepper` | UI Stepper | 15 (4) |
| Screen & Menus (UI) | Drop-Down List | `UIDropdown` | UI Dropdown, Dropdown | 15 (4) |
| Screen & Menus (UI) | Star Rating | `UIRating` | UI Rating | 9 (3) |
| Screen & Menus (UI) | Scrolling Area | `UIScrollView` | UI Scroll View, Scroll View | 11 (3) |
| Screen & Menus (UI) | Auto Arrange | `UILayoutGroup` | UI Layout Group, Layout Group | 11 (4) |
| Screen & Menus (UI) | Screen Position Frame | `UIFrame` | UI Frame, UI Frame (anchors + pivot) | 7 (3) |
| Screen & Menus (UI) | Stretch Rules | `UIFlexItem` | UI Flex Item, UI Flex Item (grow / shrink) | 4 (3) |
| Screen & Menus (UI) | Clip Inside | `UIMask` | UI Mask, UI Mask (clip children) | 1 (1) |
| Screen & Menus (UI) | Safe Area | `UISafeArea` | UI Safe Area | 4 (4) |
| Screen & Menus (UI) | Keep Shape | `UIAspectRatio` | UI Aspect Ratio, UI Aspect Ratio (keeps a shape) | 5 (2) |
| Screen & Menus (UI) | Click Handler | `EventSystem` | Event System | 7 (2) |
| Screen & Menus (UI) | Screen From File | `UIDocument` | UI Document | 1 (1) |
| Screen & Menus (UI) | Screen Style | `UITheme` | UI Theme, UI Theme (colors, radius, shadow), Theme | 36 (5) |
| Screen & Menus (UI) | Style Role | `UIStyleVariant` | UI Style Variant, UI Style Variant (theme role) | 5 (2) |
| Screen & Menus (UI) | Aim Mark | `Crosshair` | Reticle | 24 (4) |
| Screen & Menus (UI) | Loading Screen | `LoadingScreen` | Loading Screen | 45 (4) |
| Screen & Menus (UI) | Pause Menu | `PauseMenu` | Pause Menu | 0 (0) |
| Screen & Menus (UI) | Touch Stick | `VirtualJoystick` | Virtual Joystick | 11 (3) |
| Screen & Menus (UI) | Touch Arrows | `TouchDPad` | D-Pad, Touch D-Pad | 9 (3) |
| Screen & Menus (UI) | Touch Button | `TouchButton` | Touch Button | 9 (3) |
| Screen & Menus (UI) | Key Chooser | `UIKeybindField` | UI Keybind Field | 17 (3) |
| Screen & Menus (UI) | Draggable Screen Piece | `UIDraggable` | UI Draggable | 8 (3) |
| Screen & Menus (UI) | Drop Spot | `UIDropTarget` | UI Drop Target | 0 (0) |
| Screen & Menus (UI) | List | `UIListView` | UI List View, List View | 0 (0) |
| Screen & Menus (UI) | Tabs | `UITabs` | UI Tabs | 0 (0) |
| Screen & Menus (UI) | Pop-Up Window | `UIModal` | UI Modal, UI Modal (dialog), Dialog | 0 (0) |
| Screen & Menus (UI) | Short Message | `UIToast` | UI Toast, Toast, Notification | 0 (0) |
| Screen & Menus (UI) | Right-Click Menu | `UIContextMenu` | UI Context Menu, UI Context Menu (right-click) | 0 (0) |
| Screen & Menus (UI) | Search Box | `UISearchBar` | UI Search Bar | 12 (2) |
| Screen & Menus (UI) | Date and Time Picker | `UIDateTimePicker` | UI Date and Time | 14 (4) |
| Screen & Menus (UI) | File Picker | `UIFilePicker` | UI File Picker | 10 (2) |
| Screen & Menus (UI) | Colour Picker | `UIColorPicker` | UI Color Picker, Color Picker | 0 (0) |
| Screen & Menus (UI) | Colour Square | `UIColorSquare` | UI Color Square | 11 (3) |
| Screen & Menus (UI) | Fold-Out Sections | `UIAccordion` | UI Accordion | 8 (2) |
| Screen & Menus (UI) | Path Trail | `UIBreadcrumbs` | UI Breadcrumbs | 8 (1) |
| Screen & Menus (UI) | Page Numbers | `UIPagination` | UI Pagination | 10 (3) |
| Screen & Menus (UI) | Loading Placeholder | `UISkeleton` | UI Skeleton | 8 (2) |
| Screen & Menus (UI) | Slide-Up Panel | `UIBottomSheet` | UI Bottom Sheet | 11 (3) |
| Screen & Menus (UI) | Menu Bar | `UIMenuBar` | UI Menu Bar | 12 (1) |
| Screen & Menus (UI) | Tool Bar | `UIToolbar` | UI Toolbar | 13 (2) |
| Screen & Menus (UI) | Tree List | `UITreeView` | UI Tree View | 14 (1) |
| Screen & Menus (UI) | Table | `UIDataTable` | UI Data Table | 18 (3) |
| Screen & Menus (UI) | Step-by-Step Pages | `UIWizard` | UI Wizard | 16 (2) |
| Screen & Menus (UI) | Form | `UIFormGroup` | UI Form Group | 18 (2) |
| Screen & Menus (UI) | Text Rules | `UIInputValidator` | UI Input Validator, UI Input Validator (rules for an input field) | 13 (5) |
| Screen & Menus (UI) | Link to Value | `UIBind` | UI Bind, UI Bind (widget <-> variable) | 3 (2) |
| Screen & Menus (UI) | Show a Value | `UITextBind` | UI Text Bind, UI Text Bind (show a variable) | 0 (0) |
| Screen & Menus (UI) | Value Bar Link | `UIBarBind` | UI Bar Bind, UI Bar Bind (var -> progress bar) | 0 (0) |
| Screen & Menus (UI) | Show When | `UIVisibleIf` | UI Visible If, UI Visible If (show from a condition) | 3 (2) |
| Screen & Menus (UI) | List From Values | `UIListBind` | UI List Bind, UI List Bind (array -> list) | 3 (3) |
| Screen & Menus (UI) | Key Order | `UIFocusHint` | UI Focus Hint, UI Focus Hint (tab order, links) | 5 (3) |
| Screen & Menus (UI) | Clickable Links in Text | `UIRichLinks` | UI Rich Links, UI Rich Links (clickable [url] text) | 2 (1) |
| Screen & Menus (UI) | Wheel Menu | `UIRadialMenu` | UI Radial Menu, Weapon Wheel | 14 (3) |
| Screen & Menus (UI) | Defeat List | `UIKillFeed` | UI Kill Feed, Kill Feed | 14 (2) |
| Screen & Menus (UI) | Ammo Count | `UIAmmoCounter` | UI Ammo Counter | 17 (3) |
| Screen & Menus (UI) | Action Prompt | `UIInteractionPrompt` | UI Interaction Prompt | 14 (3) |
| Screen & Menus (UI) | Goal List | `UIObjectiveTracker` | UI Objective Tracker | 11 (3) |
| Screen & Menus (UI) | Compass Bar | `UICompass` | UI Compass | 14 (2) |
| Screen & Menus (UI) | Item Card | `UIItemTooltipCard` | UI Item Tooltip Card | 13 (2) |
| Screen & Menus (UI) | Ability Button | `UIAbilityIcon` | UI Ability Icon, UI Ability Icon (on a Radial Progress) | 8 (3) |
| Screen & Menus (UI) | Pop-Up Numbers | `UIDamageNumbers` | UI Damage Numbers, UI Damage Numbers (floating text), Damage Numbers | 14 (3) |
| Screen & Menus (UI) | Talk Box | `UIDialogueBox` | UI Dialogue Box, UI Dialogue Box (typing text + choices) | 4 (2) |
| Screen & Menus (UI) | Bag Slots | `UISlotGrid` | UI Slot Grid | 0 (0) |
| Screen & Menus (UI) | Bag Slots Link | `UIInventoryBind` | UI Inventory Bind, UI Inventory Bind (slot grid shows the Inventory) | 3 (2) |
| Screen & Menus (UI) | Mini Map | `Minimap` | Mini-map | 0 (0) |
| Screen & Menus (UI) | Map Marker | `MinimapBlip` | Minimap Blip | 0 (0) |
| Screen & Menus (UI) | Floating Label | `WorldUI` | World UI, World UI (3D label) | 0 (0) |
| Screen & Menus (UI) | Hover Hint | `UITooltip` | UI Tooltip, Tooltip | 0 (0) |
| Screen & Menus (UI) | UI in the World | `WorldSpaceUI` | World Space UI, World Space UI (3D) | 0 (0) |
| Screen & Menus (UI) | Settings Screen Link | `SettingsScreen` | Settings Screen | 0 (0) |
| Screen & Menus (UI) | Captions on Screen | `CaptionOverlay` | Caption Overlay | 0 (0) |
| Game Rules (No-Code) | Area Effect | `Volume` | Zone | 20 (4) |
| Game Rules (No-Code) | Block Builder | `BlockBuilder` | Block Builder, Block Builder (voxel) | 0 (0) |
| Game Rules (No-Code) | Build Mode | `BuildMode` | Build Mode, Build Mode (players build + wire), Build Mode (players build) | 0 (0) |
| Game Rules (No-Code) | Player-Editable | `Buildable` | Buildable (players may edit) | 4 (2) |
| Game Rules (No-Code) | Base Builder | `StructureBuilder` | Structure Builder | 0 (0) |
| Game Rules (No-Code) | Detection Zone | `TriggerZone` | Trigger Zone, Trigger Zone (event), Trigger Collider, Trigger | 6 (4) |
| Game Rules (No-Code) | Pickup | `Collectible` | Collectible (pickup -> score), Coin | 6 (4) |
| Game Rules (No-Code) | Hurts on Touch | `DamageOnTouch` | Damage On Touch, Damage On Touch (hazard), Hazard | 6 (4) |
| Game Rules (No-Code) | Teleporter | `Teleporter` | Portal | 4 (4) |
| Game Rules (No-Code) | Jump Pad | `JumpPad` | Jump Pad, Jump Pad (launch on touch), Bounce Pad | 5 (3) |
| Game Rules (No-Code) | Checkpoint | `CheckpointTrigger` | Checkpoint Trigger, Save Point | 7 (4) |
| Game Rules (No-Code) | Spawner | `Spawner` | Spawn Point | 13 (5) |
| Game Rules (No-Code) | Disappear After | `Lifetime` |  | 1 (1) |
| Game Rules (No-Code) | Drag in World | `Draggable` | Draggable (item) | 9 (3) |
| Game Rules (No-Code) | Drop Place | `DropZone` | Drop Zone, Drop Zone (item) | 1 (1) |
| Game Rules (No-Code) | Switch | `LogicSource` | Logic Source, Logic Source (button / plate / zone / timer) | 0 (0) |
| Game Rules (No-Code) | Switch Receiver | `LogicTarget` | Logic Target, Logic Target (door / light / spawner / event) | 0 (0) |
| Game Rules (No-Code) | Projectile | `Projectile3D` | Projectile 3D, Bullet | 8 (4) |
| Game Rules (No-Code) | Close Attack | `MeleeAttacker` | Melee Attacker, Melee | 19 (4) |
| Game Rules (No-Code) | Gun | `RangedWeapon` | Ranged Weapon, Ranged Weapon (gun) | 18 (5) |
| Game Rules (No-Code) | Conversation | `DialogueRunner` | Dialogue Runner, Dialogue Runner (talk with E), Dialogue | 0 (0) |
| Game Rules (No-Code) | Story Notes | `StoryState` | Story State, Story State (story variables) | 0 (0) |
| Game Rules (No-Code) | Turn Taker | `TurnManager` | Turn Manager | 0 (0) |
| Game Rules (No-Code) | Keep When Saving | `Saveable` | Saveable (keep when saving) | 0 (0) |
| Game Rules (No-Code) | Save Settings | `SaveConfig` | Save Settings, Save Settings (autosave) | 3 (3) |
| Game Rules (No-Code) | Auto Save | `AutoSave` | Auto Save | 0 (0) |
| Game Rules (No-Code) | Action List | `ActionList` | Actions, Action List (older visual script) | 0 (0) |
| Game Rules (No-Code) | Builder Mode | `BuilderMode` | Builder Mode, Builder Mode (in-game) | 0 (0) |
| Game Rules (No-Code) | Built Piece | `BuildPiece` | Build Piece | 0 (0) |
| Items, Stats & Quests | Pick Up Prompt | `HoldPrompt` | Hold Prompt | 0 (0) |
| Items, Stats & Quests | Holdable Item | `HoldableObject` | Holdable Object | 0 (0) |
| Items, Stats & Quests | Inventory | `Inventory` | Bag | 0 (0) |
| Items, Stats & Quests | Item on the Ground | `ItemPickup` | Item Pickup | 0 (0) |
| Items, Stats & Quests | Loot Drop | `LootSource` | Loot Source, Loot Table | 0 (0) |
| Items, Stats & Quests | Chest | `ChestInventory` | Chest / Container, Container | 0 (0) |
| Items, Stats & Quests | Worn Items | `Equipment` | Gear | 0 (0) |
| Items, Stats & Quests | Character Numbers | `Stats` | Attributes | 0 (0) |
| Items, Stats & Quests | Crafting | `Crafting` |  | 0 (0) |
| Items, Stats & Quests | Crafting Screen | `CraftingMenu` | Crafting Menu, Crafting Menu (auto UI) | 0 (0) |
| Items, Stats & Quests | Workbench | `CraftingStation` | Crafting Station | 0 (0) |
| Items, Stats & Quests | Usable Items | `Consumables` | Consumables (items -> stats) | 0 (0) |
| Items, Stats & Quests | Quest List | `QuestLog` | Quest Log, Quest Log (one per scene), Quests | 0 (0) |
| Items, Stats & Quests | Quest Step Area | `QuestTrigger` | Quest Trigger, Quest Trigger (reach zone) | 0 (0) |
| Items, Stats & Quests | Survival Needs | `SurvivalStats` | Survival Stats, Survival Stats (native) | 0 (0) |
| Items, Stats & Quests | Survival Save | `SurvivalSave` | Survival Save / Load | 0 (0) |
| Items, Stats & Quests | Survival Area | `SurvivalZone` | Survival Zone, Survival Zone (trigger) | 0 (0) |
| Items, Stats & Quests | Health | `HealthStat` | Stat: Health | 0 (0) |
| Items, Stats & Quests | Hunger | `HungerStat` | Stat: Hunger | 0 (0) |
| Items, Stats & Quests | Thirst | `ThirstStat` | Stat: Thirst | 0 (0) |
| Items, Stats & Quests | Stamina | `StaminaStat` | Stat: Stamina | 0 (0) |
| Items, Stats & Quests | Air | `OxygenStat` | Stat: Oxygen, Oxygen | 0 (0) |
| Items, Stats & Quests | Body Warmth | `TemperatureStat` | Stat: Temperature, Temperature | 0 (0) |
| Items, Stats & Quests | Tiredness | `SleepStat` | Stat: Sleep / Energy, Energy | 0 (0) |
| Items, Stats & Quests | Calm | `SanityStat` | Stat: Sanity, Sanity | 0 (0) |
| Items, Stats & Quests | Radiation | `RadiationStat` | Stat: Radiation | 0 (0) |
| Items, Stats & Quests | Poison | `PoisonStat` | Stat: Poison | 0 (0) |
| Items, Stats & Quests | Bleeding | `BleedingStat` | Stat: Bleeding | 0 (0) |
| Items, Stats & Quests | Wetness | `WetnessStat` | Stat: Wetness | 0 (0) |
| Items, Stats & Quests | Carry Weight | `CarryWeightStat` | Stat: Carry Weight | 0 (0) |
| Items, Stats & Quests | Status Effects | `StatusEffectStat` | Status Effects | 0 (0) |
| Items, Stats & Quests | Hotbar and Backpack Screen | `InventoryUI` | Inventory UI, Inventory UI (hotbar + backpack) | 0 (0) |
| Items, Stats & Quests | Grid Bag | `GridInventory` | Grid Inventory | 0 (0) |
| Items, Stats & Quests | Grid Bag Screen | `GridInventoryUI` | Grid Inventory UI | 0 (0) |
| Online Play | Online Game Host | `NetworkManager` | Network Manager | 0 (0) |
| Online Play | Online Copy | `NetworkSync` | Network Sync, Network Sync (replicate transform) | 5 (2) |
| Online Play | Online Object | `NetworkObject` | Network Object | 3 (1) |
| Online Play | Online Position | `NetworkTransform` | Network Transform | 0 (0) |
| Online Play | Online Player Maker | `NetworkPlayerSpawner` | Network Player Spawner | 6 (3) |
| Online Play | Online Movement Look | `NetworkAvatarMotion` | Network Avatar Motion | 3 (2) |
| Online Play | Shared Value | `SyncVar` | Sync Var, Network Variable | 2 (2) |
| Online Play | Online Inventory | `NetInventory` | Net Inventory, Net Inventory (host-owned) | 0 (0) |
| Online Play | Cheat Protection | `AntiCheatConfig` | Anti-Cheat Config, Anti-Cheat | 0 (0) |
| Online Play | Message Check | `NetValidator` | Net Validator, Net Validator (RPC rule) | 0 (0) |
| Scripts | Script | `ScriptComponent` | Script, OkayScript | 0 (0) |
| Scripts | Visual Script | `VisualScriptComponent` | Visual Script, Node Script | 0 (0) |
| Tools & Advanced | Position, Rotation & Size | `Transform` |  | 5 (0) |
| Tools & Advanced | Object | `GameObject` | Game Object, GameObject settings | 6 (0) |
| Tools & Advanced | Detail by Distance | `LODGroup` | LOD Group, Level of Detail | 0 (0) |
| Tools & Advanced | View Blocker | `Occluder` | Occlusion | 0 (0) |
| Tools & Advanced | Old Hand | `FirstPersonHand` | Hand (legacy) | 0 (0) |
| Tools & Advanced | Live Reload | `UIHotReload` | UI Hot Reload, UI Hot Reload (watch a UI file) | 4 (2) |
| Tools & Advanced | Remove After Time | `TimedDestroy` | Timed Destroy | 1 (1) |
