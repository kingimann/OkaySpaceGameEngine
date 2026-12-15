// Display names: the table. This file is THE single home for the display names, descriptions, examples, setting labels,
// tooltips and the Basic / Advanced grouping the editor shows (okay/Scene/DisplayNames.hpp). The editor's own words
// (menus, panels, toolbar) are the "word" rows at the top. Do not keep a second list anywhere else: add a row here.
//
// Only the words people read live here. Type names (the "part" key), scene-file record names, script API names and the
// C++ classes never change; every old shown name goes in "also:" so search still finds it.
//
// Row format (plain text, one block per part, a blank line ends a block, # starts a comment):
//   category <name>                     a group of Add Part, in list order
//   oldcategory <old> = <new>           where a menu row the table does not know goes, by its old group
//   word <key> = <shown> | <tooltip> | also: a, b      an editor word (key = the word the code uses today)
//   part <TypeName> = <Plain Name>
//   in: <category>
//   about: <one plain sentence, at most 20 words>
//   example: Use it to ... (at most 20 words)
//   also: <old name> | <old name> | ...  (old shown names, technical names, other words people search with)
//   basic: <property> <property> ...    the settings shown without opening Advanced (usually 3-6)
//   field <property>: <Label> | <tooltip>
//   row <old menu text> => <new menu text>   a second Add Part row for the same part (a ready-made setup)
//
// Plain words: say what it does, not how it works inside. When a technical word cannot be avoided, the tooltip says what
// it means in one line. Names are our own words (rule 19a): no other product's names or trademarks.
// Each chunk stays well under 16 KB so every compiler takes it.
#include <cstddef>

namespace okay {
namespace displaynames {
namespace detail {

static const char* const kChunks[] = {
// ---- Groups and editor words ---------------------------------------------------------------------------------------
R"WORDS(
category Shapes & Looks
category Lights & Camera
category Physics
category Characters & Movement
category Animation
category Sound
category Effects & Weather
category World & Terrain
category Screen & Menus (UI)
category Game Rules (No-Code)
category Items, Stats & Quests
category Online Play
category Scripts
category Tools & Advanced

oldcategory Rendering = Shapes & Looks
oldcategory Animation = Animation
oldcategory Physics 2D = Physics
oldcategory Physics 3D = Physics
oldcategory Environment = Effects & Weather
oldcategory Lighting = Lights & Camera
oldcategory Camera = Lights & Camera
oldcategory Scripts = Scripts
oldcategory Audio = Sound
oldcategory Gameplay = Game Rules (No-Code)
oldcategory No-Code Mechanics = Game Rules (No-Code)
oldcategory RPG / Turn-Based = Items, Stats & Quests
oldcategory UI = Screen & Menus (UI)

# The editor's words (docs/design/editor_redesign.md section 2; the owner chose these on 2026-11-29). The design work adds
# the rest of its rows here.
word GameObject = Object | A thing in your scene: a box, a player, a light, a sound. | also: GameObject, Game Object
word Hierarchy = Objects | Every object in this scene. Drag one onto another to put it inside. | also: Hierarchy
word Inspector = Object Settings | Change the selected object here. | also: Inspector
word Component = Part | One piece of what an object does: how it looks, moves, sounds or reacts. | also: Component
word Add Component = Add Part | Give this object something new to do: physics, sound, a script, a light. | also: Add Component
word Prefab = Object Template | An object you saved to reuse. Change it once and every copy changes. | also: Prefab
word Transform = Position, Rotation & Size | Where the object is, which way it faces and how big it is. | also: Transform
word Assets = Files | Your pictures, sounds, models and scripts. Drag one into the scene to use it. | also: Assets, Project
word Build = Export Game | Make a game file other people can play without the editor. | also: Build, Build Game
word Console = Messages | What the game and the editor have to tell you, including mistakes. | also: Console
word Static = Fixed Object | Tick when this object never moves. Its light and shadows can then be drawn faster. | also: Static
word Advanced = Advanced | Settings most games never change. Open it when you need finer control. | also: More settings
word Technical names = Show technical names | Show the engine's own names (Rigidbody3D, AudioSource) instead of the plain names. | also: Developer names
)WORDS",

// ---- Shapes & Looks -------------------------------------------------------------------------------------------------
R"LOOKS(
part Transform = Position, Rotation & Size
in: Tools & Advanced
about: Where the object is, which way it faces and how big it is.
example: Use it to place a crate on a table and make it twice as big.
also: Transform
field position: Position | Where the object is, in metres from its parent (or from the middle of the world).
field eulerAngles: Rotation | How far the object is turned around each axis, in degrees.
field scale: Size | How big the object is. 1 is its normal size, 2 is twice as big.
field rotation: Rotation (exact) | The turn stored exactly (a quaternion: four numbers that describe a turn).

part GameObject = Object
in: Tools & Advanced
about: The object's own settings: its name, whether it is shown, its tag and its layer.
example: Use it to rename the player or tag every enemy "Enemy".
also: Game Object | GameObject settings
field name: Name | What this object is called in the Objects list and in scripts.
field active: Show | Untick to hide and switch off this object while the game runs.
field tag: Tag | A word you give objects so scripts can find them, for example "Enemy".
field isStatic: Fixed Object | Tick when this object never moves, so its light and shadows can be drawn faster.
field layer: Layer | Which group the object is in, for cameras and collisions. Most games never change it.

part SpriteRenderer = Picture
in: Shapes & Looks
about: Shows a flat 2D picture on this object.
example: Use it to show a coin, a tree or a hero in a 2D game.
also: Sprite Renderer | SpriteRenderer | Sprite
basic: texture color size flipX
field texture: Picture | The picture file to show.
field color: Tint | A colour mixed over the picture. White keeps the picture as it is.
field size: Size | How big the picture is, in world units.
field flipX: Mirror Left-Right | Show the picture mirrored, for a character walking the other way.
field sortOrder: Draw Order | Pictures with a higher number are drawn in front of lower ones.

part MeshRenderer = 3D Look
in: Shapes & Looks
about: Draws a 3D shape or model on this object, with its colour and surface.
example: Use it to make a red cube, a stone wall or a shiny car body.
also: Mesh Renderer | Mesh Renderer (3D) | MeshRenderer | Mesh | Look
basic: meshPath color texture metallic roughness castShadows
field meshPath: Model File | The 3D model to draw. Empty shows the built-in shape.
field color: Colour | The main colour of the surface.
field texture: Picture | A picture wrapped around the shape.
field metallic: Metal | 0 looks like plastic or wood, 1 looks like polished metal.
field castShadows: Casts Shadows | The shape throws a shadow on things behind it.
field emissive: Glow | Makes the surface give off its own light colour.
field specular: Shine | How bright the shiny highlight is.
field clearCoat: Clear Coat | A clear glossy layer on top, like car paint or varnish.
field clearCoatRoughness: Clear Coat Roughness | How rough the clear layer is: 0 is a mirror.
field sheenColor: Sheen | The soft bright edge of cloth and velvet. Black is none.
field sheenRoughness: Sheen Spread | How widely the sheen spreads over the surface.
field subsurface: Subsurface | Light that soaks into skin, wax or leaves and comes out further on.
field subsurfaceColor: Subsurface Colour | The colour light takes inside the material.
field subsurfaceRadius: Light Spread | How far light travels under the surface before it comes out again, in metres (skin: about 0.01). The light is softened across the surface by this much.
field thickness: Thickness | How thick the object is in metres where light passes through it.
field anisotropy: Brushed Highlights | Stretches highlights along one direction, as on brushed metal or hair.
field anisotropyRotation: Brushed Direction | The direction of the stretch, in degrees from the texture's u.
field emissiveStrength: Glow Strength | Multiplies the glow colour. Above 1 it glows past white and blooms.
field transmission: See-Through | How much light passes through the surface, as in glass or water. 0 is solid, 1 is clear.
field ior: Light Bending (IOR) | Index of refraction: how much light bends passing through. Glass is 1.5, water 1.33.
field attenuationColor: Tint Inside | The colour light takes inside tinted glass. Thicker parts take more of it.
field attenuationDistance: Tint Distance | Metres of material after which light has the tint colour. 0 means no tint.
field clearCoatMap: Clear Coat Map | A picture of where the clear layer is (its red channel).
field clearCoatRoughnessMap: Clear Coat Roughness Map | A picture of the clear layer's roughness (its green channel).
field sheenColorMap: Sheen Map | A picture of the sheen's colour.
field sheenRoughnessMap: Sheen Spread Map | A picture of how widely the sheen spreads (its alpha channel).
field anisotropyMap: Brushed Map | A picture of the brushed direction (red and green) and strength (blue).
field heightMap: Height Picture | A grey picture of the surface's height: white is the top, black the deepest part. The flat surface then shows real depth as the camera moves (parallax occlusion mapping).
field heightScale: Depth | How deep the black parts of the Height Picture lie, as a share of one repeat of the texture. 0.05 is a twentieth of its width.
field heightShadows: Depth Shadows | The high parts of the Height Picture shade the low parts from the sun.
field heightClipEdges: Cut Off At Edges | Cuts the surface off where the depth runs past the texture's edge, so the edge of a panel shows its real outline. Leave off where the texture wraps around the object.
field alphaCutoff: Cut-Out Level | Parts of the colour picture less opaque than this are cut away: they are not drawn, cast no shadow and hide nothing (leaves, fences, grass). The rest is solid. 0 leaves it off, and the picture's see-through parts blend as before.
field emissiveNits: Glow Brightness (nits) | The glow in real-world units: nits are candela per square metre (a phone screen is about 500), on the same scale as lights in lux and lumens. 0 leaves it off.
field roughness: Roughness | 0 is a mirror, 1 is fully rough (no sharp reflection). Auto takes it from the highlight size (shininess).
field normalMap: Bump Picture | A special picture that makes a flat surface look bumpy (a normal map).
field shader: Style | How the surface is drawn: lit, cartoon, flat colour and more (the shader).

part TextRenderer = Text
in: Shapes & Looks
about: Shows words in the world or on the screen.
example: Use it to show a sign that says "Shop" or a score on the screen.
also: Text | Text Renderer | TextRenderer
basic: text color pixelSize align screenSpace
field text: Text | The words to show.
field color: Colour | The colour of the letters.
field pixelSize: Letter Size | How tall the letters are.
field align: Line Up | Left, centre or right.
field screenSpace: On the Screen | Tick to draw on the screen instead of in the world.

part ParticleSystem = Particle Effect
in: Effects & Weather
about: Sprays many small pictures to make smoke, fire, sparks, rain or magic.
example: Use it to make a campfire smoke or sparks fly from a sword.
also: Particle System | ParticleSystem | Particles | Emitter
basic: emissionRate startLifetime startSize startColor startVelocity loop
field emissionRate: Amount per Second | How many particles appear every second.
field startLifetime: Life (seconds) | How long each particle lasts before it disappears.
field startSize: Size | How big each particle starts.
field startColor: Colour | The colour each particle starts with.
field startVelocity: Speed and Direction | Which way and how fast the particles fly out.
field loop: Keep Going | Start again when finished, so the effect never stops.
field castShadows: Casts Shadows | The particles block part of the sun's and the lamps' light, so smoke and dust cast a soft, partial shadow (a puff lets through what it does not cover).
field sheetColumns: Flipbook Columns | The picture is a grid of animation frames: how many across (1 = not a flipbook).
field sheetRows: Flipbook Rows | How many frames down the picture's grid; the frames play left to right, top to bottom.
field sheetCycles: Flipbook Cycles | How many times each particle plays the frames over its life.
field sheetBlend: Smooth Flipbook | Mix each frame into the next as the particle ages, so the animation does not step.
field collideSeen: Collide with What the Camera Sees | With Collision on, particles also bounce off any surface the camera saw in the last frame or two (walls, props, characters); off the screen or hidden behind something, they pass through.

part LODGroup = Detail by Distance
in: Tools & Advanced
about: Swaps in simpler models when the object is far away, so the game runs faster.
example: Use it to draw a simple tree far away and a detailed one up close.
also: LOD Group | LODGroup | Level of Detail

part ReflectionProbe = Reflection Probe
in: Lights & Camera
about: Makes shiny surfaces in an area reflect that area (a room, a hall) instead of the sky.
example: Use it in a room so a polished floor shows the walls and the lamps.
also: Reflection Probe | ReflectionProbe | Reflection Capture | Cubemap Probe
field size: Area Size | The box it covers, in metres, centred on the object.
field blendDistance: Blend Edge | How far inside the box it fades to the sky.
field resolution: Detail | Texels per side of each of its six pictures (64 to 256).
field intensity: Brightness | How bright the reflection is.
field boxProjection: Room Fit | Reflect the walls where they really are (rooms). Off for open spaces.

part Occluder = View Blocker
in: Tools & Advanced
about: Marks a big solid object, so things hidden behind it are not drawn.
example: Use it on a large wall so rooms behind it cost nothing to draw.
also: Occluder | Occlusion

part MeshModifiers = Shape Changers
in: Shapes & Looks
about: Bends, twists, rounds or copies a shape without changing the original model.
example: Use it to round the edges of a box or bend a pipe.
also: Modifiers | Modifiers (non-destructive) | MeshModifiers

part Character = Ready-Made Character
in: Characters & Movement
about: A blocky person you can dress and colour, with built-in animations like walk, run and wave.
example: Use it to add a shopkeeper who waves when you come close.
also: Character | Humanoid

part SpriteAnimator = Flipbook Animation
in: Animation
about: Plays a row of pictures one after another, like a flipbook.
example: Use it to make a 2D hero's legs move while walking.
also: Sprite Animator | SpriteAnimator

part FirstPersonHand = Old Hand
in: Tools & Advanced
about: The older single hand shown in front of a first person camera. Use First Person Hands for new games.
example: Use it only in old projects that already have it.
also: Hand (legacy) | FirstPersonHand

part FirstPersonHands = First Person Hands
in: Characters & Movement
about: Shows the player's own hands and held item in front of a first person camera.
example: Use it to show hands holding a torch while exploring a cave.
also: FirstPersonHands | Viewmodel

part Flashlight = Torch
in: Lights & Camera
about: A light the player can switch on and off with a key.
example: Use it to give the player a torch for a dark forest.
also: Flashlight
basic: toggleKey on range intensity
field toggleKey: Switch Key | The key that turns the torch on and off.
field on: On | Whether the torch is on when the game starts.
field range: Reach | How far the light reaches, in metres.
field intensity: Brightness | How bright the light is.

part LineRenderer = Line
in: Shapes & Looks
about: Draws a line through a list of points.
example: Use it to draw a laser beam, a rope or a path on the ground.
also: Line Renderer | LineRenderer

part TrailRenderer = Trail
in: Effects & Weather
about: Leaves a fading ribbon behind the object as it moves.
example: Use it to leave a glowing streak behind a thrown ball.
also: Trail Renderer | TrailRenderer

part SplineMesh = Shape Along a Path
in: World & Terrain
about: Stretches a shape along a curved path to make roads, pipes and fences.
example: Use it to build a winding road over hills.
also: Spline Mesh | SplineMesh

part Decal = Sticker
in: Shapes & Looks
about: Paints a picture onto the surfaces inside its box, like a sticker. It can add bumps or change the shine.
example: Use it to add a crack, a puddle or a painted sign on a wall.
also: Decal Projector | Decal

part Cable = Hanging Rope
in: Shapes & Looks
about: A rope or cable that sags between two objects. Only a look: it does not pull on anything.
example: Use it to hang power lines between poles.
also: Cable | Cable (rope with sag)

part Foliage = Plant Painter
in: World & Terrain
about: Lets you paint grass, flowers and bushes onto the ground.
example: Use it to cover a meadow in grass and flowers.
also: Foliage | Foliage (paint plants)

part SkinnedMesh = Bendable Model
in: Animation
about: A model with bones inside, so its arms and legs can bend.
example: Use it for an imported character that plays its own animations.
also: Skinned Mesh | SkinnedMesh

part BlendShapes = Face and Shape Sliders
in: Animation
about: Sliders that morph a model between shapes, like a smile or a blink.
example: Use it to make a character smile or close its eyes.
also: Blend Shapes | BlendShapes | Morph Targets
)LOOKS",

// ---- Lights & Camera ------------------------------------------------------------------------------------------------
R"LIGHTS(
part Light = Light
in: Lights & Camera
about: Lights up the scene: sunlight, a lamp or a spotlight.
example: Use it to add sunlight, or a lamp that lights a small room.
also: Directional Light | Point Light | Spot Light | Light source
basic: type color intensity range castShadows
field type: Kind | Directional: like the sun, from one direction. Point: all around. Spot: a cone. Area: from a flat rectangle.
field color: Colour | The colour of the light.
field intensity: Brightness | How bright the light is.
field range: Reach | How far a lamp or spotlight reaches, in metres.
field castShadows: Casts Shadows | Objects in this light throw shadows.
field spotAngle: Cone Width | How wide a spotlight's cone is, in degrees.
field cookie: Light Pattern | A picture the light shines through, like a window frame.

part Camera = Camera
in: Lights & Camera
about: What the player sees: the game is drawn from this camera.
example: Use it to show the game from above, from behind the player or from the side.
also: Camera | Main Camera
basic: projection fieldOfView orthographicSize backgroundColor
field projection: View Type | Perspective shows depth like real eyes; Orthographic is flat, good for 2D.
field fieldOfView: View Width | How wide the camera sees, in degrees. Bigger sees more.
field orthographicSize: Zoom (flat view) | How much a flat view shows. Bigger shows more.
field backgroundColor: Background Colour | The colour behind everything when there is no sky.
field nearClip: Closest Distance | Things closer than this are not drawn.
field farClip: Farthest Distance | Things farther than this are not drawn.

part CameraFollow = Follow Camera
in: Lights & Camera
about: Makes the camera follow an object smoothly.
example: Use it to keep the camera on the player as they run.
also: Camera Follow | CameraFollow
basic: targetName offset smoothing
field targetName: Follow | The name of the object to follow.
field offset: Distance from It | Where the camera sits compared with the object.
field smoothing: Smoothness | Higher numbers follow more gently.

part VirtualCamera = Camera Shot
in: Lights & Camera
about: One camera position and behaviour; the Camera Director switches between shots for you.
example: Use it for a shot that follows the player and another for a boss close-up.
also: Virtual Camera | VirtualCamera | Camera Rig
row Camera Rig => Ready-Made Follow Shot
basic: priority follow lookAt followOffset fieldOfView
field priority: Importance | The shot with the highest number is the one shown.
field follow: Follow | The object this shot moves with.
field lookAt: Look At | The object this shot points at.
field followOffset: Distance from It | Where the camera sits compared with the followed object.
field fieldOfView: View Width | How wide the shot sees, in degrees.

part CinemachineBrain = Camera Director
in: Lights & Camera
about: Sits on the real camera and blends smoothly between your camera shots.
example: Use it so the view glides from the player shot to a door close-up.
also: CinemachineBrain | Camera Brain | Camera Director (brain)
basic: blendTime blendStyle
field blendTime: Switch Time | How many seconds the move from one shot to the next takes.
field blendStyle: Switch Style | How the move speeds up and slows down.

part CameraRoom = Camera Room
in: Lights & Camera
about: A box the camera stays inside while the player is in it.
example: Use it so the camera stops at the walls of each room.
also: Camera Room | CameraRoom
basic: size
field size: Room Size | How big the room is, in metres.

part CameraZone = Camera Zone
in: Lights & Camera
about: An area that changes the camera shot while the player is inside.
example: Use it to pull the camera back when the player enters a big hall.
also: Camera Zone | CameraZone
basic: size priority fieldOfView
field size: Zone Size | How big the area is, in metres.
field priority: Importance | When zones overlap, the higher number wins.
field fieldOfView: View Width | How wide the camera sees inside this zone.

part DollyPath = Rail Track
in: Lights & Camera
about: A fixed path a camera or any object can ride along, like a camera on rails.
example: Use it for a smooth fly-over of your level at the start.
also: Dolly Path | DollyPath

part DollyCart = Rail Rider
in: Lights & Camera
about: Moves this object along a Rail Track at a set speed.
example: Use it to glide a camera along a track during a cutscene.
also: Dolly Cart | DollyCart
)LIGHTS",

// ---- Physics -----------------------------------------------------------------------------------------------------------
R"PHYS(
part Rigidbody3D = Physics Body
in: Physics
about: Moves this object by physics: gravity, pushes and hits. It can also be moved only by scripts, or never.
example: Use it to make a ball bounce down the stairs.
also: Rigidbody | Rigidbody3D | Rigidbody 3D | Rigid Body
basic: bodyType mass gravityScale bounciness friction
field bodyType: Moves By | Dynamic: physics moves it. Kinematic: only your scripts move it. Static: it never moves.
field mass: Weight | How heavy it is, in kilograms. Heavy things push light things away.
field gravityScale: Gravity Strength | 1 is normal gravity, 0 floats, 2 falls twice as hard.
field bounciness: Bounciness | 0 does not bounce, 1 bounces back as high as it fell.
field friction: Grip | How much it slows when sliding. 0 is ice, 1 is rubber.
field drag: Air Slowdown | How quickly it slows down while moving through the air.
field angularDrag: Spin Slowdown | How quickly it stops spinning.
field freezeRotation: No Tipping Over | Keeps it upright: hits and slopes do not turn it.
field allowSleep: Rest When Still | Stops working it out while it lies still. It wakes when something hits it.
field continuousCollision: Fast Object Mode | For bullets and thrown balls: checks the whole path so they do not pass through walls.
field maxFallSpeed: Fastest Fall | The fastest it may fall, in metres a second. 0 means no limit.

part Rigidbody2D = Physics Body 2D
in: Physics
about: Moves this 2D object by physics: gravity, pushes and hits, or only by scripts.
example: Use it to make a 2D crate fall and slide down a hill.
also: Rigidbody2D | Rigidbody 2D | Rigid Body 2D
basic: bodyType mass gravityScale bounciness friction
field bodyType: Moves By | Dynamic: physics moves it. Kinematic: only your scripts move it. Static: it never moves.
field mass: Weight | How heavy it is. Heavy things push light things away.
field gravityScale: Gravity Strength | 1 is normal gravity, 0 floats, 2 falls twice as hard.
field bounciness: Bounciness | 0 does not bounce, 1 bounces back as high as it fell.
field friction: Grip | How much it slows when sliding. 0 is ice, 1 is rubber.
field freezeRotation: No Tipping Over | Keeps it upright: hits do not turn it.

part BoxCollider3D = Collision Box
in: Physics
about: A solid box shape, so this object bumps into things and things land on it.
example: Use it so the player can stand on a crate.
also: Box Collider 3D | BoxCollider3D | Box Collider
basic: size isTrigger offset
field size: Size | How big the box is, in metres.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the shape away from the middle of the object.

part SphereCollider3D = Collision Ball
in: Physics
about: A solid ball shape, so this object bumps and rolls.
example: Use it on a football so it rolls on the grass.
also: Sphere Collider 3D | SphereCollider3D | Sphere Collider
basic: radius isTrigger offset
field radius: Radius | How big the ball is, from its middle to its edge, in metres.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the shape away from the middle of the object.

part CapsuleCollider3D = Collision Capsule
in: Physics
about: A solid pill shape that slides well over steps, good for people and animals.
example: Use it on a character so they slide smoothly along walls.
also: Capsule Collider 3D | CapsuleCollider3D | Capsule Collider
basic: radius height isTrigger
field radius: Radius | How thick the capsule is, in metres.
field height: Height | How tall the capsule is, in metres.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part CylinderCollider3D = Collision Cylinder
in: Physics
about: A solid shape with flat round ends.
example: Use it on barrels, pillars and coins.
also: Cylinder Collider 3D | CylinderCollider3D | Cylinder Collider
basic: radius height isTrigger
field radius: Radius | How thick it is, in metres.
field height: Height | How tall it is, in metres.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part ConeCollider3D = Collision Cone
in: Physics
about: A solid shape with a point on top.
example: Use it on traffic cones and party hats.
also: Cone Collider 3D | ConeCollider3D | Cone Collider
basic: radius height isTrigger
field radius: Radius | How wide the bottom is, in metres.
field height: Height | How tall it is, in metres.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part ConvexHullCollider3D = Collision Wrap
in: Physics
about: A solid shape shrink-wrapped around a model, with no dents or holes.
example: Use it on a rock so it rolls like its real shape.
also: Convex Hull Collider 3D | ConvexHullCollider3D | Convex Collider
basic: isTrigger offset
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the shape away from the middle of the object.

part PlaneCollider3D = Collision Floor
in: Physics
about: Endless flat ground that nothing falls through.
example: Use it as a simple floor under a test level.
also: Plane Collider 3D | PlaneCollider3D | Plane Collider
basic: isTrigger offset
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the floor up, down or sideways.

part CompoundCollider3D = Collision Group
in: Physics
about: Several simple shapes joined into one solid shape.
example: Use it for a table: one box for the top and four for the legs.
also: Compound Collider 3D | CompoundCollider3D | Compound Collider
basic: parts isTrigger
field parts: Shapes | The simple shapes that make up the whole.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part HeightfieldCollider3D = Collision Hills
in: Physics
about: Solid hilly ground made from a grid of heights.
example: Use it for rolling hills that a car can drive over.
also: Heightfield Collider 3D | HeightfieldCollider3D | Heightfield Collider
basic: columns rows heightScale
field columns: Columns | How many height points there are from left to right.
field rows: Rows | How many height points there are from front to back.
field heightScale: Height | How tall the highest hill is, in metres.

part MeshCollider3D = Collision Model
in: Physics
about: A solid shape that follows the model exactly. On a moving physics body it fills in dents instead.
example: Use it on a cave or a detailed building that does not move.
also: Mesh Collider 3D | MeshCollider3D | Mesh Collider
basic: size isTrigger
field size: Size | How big the shape is.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

)PHYS",
R"PHYS2(
part BoxCollider2D = Collision Box 2D
in: Physics
about: A solid box shape for a 2D object.
example: Use it so a 2D hero can stand on a platform.
also: Box Collider 2D | BoxCollider2D
basic: size isTrigger offset autoFit
field size: Size | How big the box is.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the shape away from the middle of the object.
field autoFit: Fit to Picture | Keeps the shape the same size as the picture.

part CircleCollider2D = Collision Circle 2D
in: Physics
about: A solid round shape for a 2D object.
example: Use it on a 2D ball or a round coin.
also: Circle Collider 2D | CircleCollider2D
basic: radius isTrigger offset autoFit
field radius: Radius | How big the circle is, from its middle to its edge.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the shape away from the middle of the object.
field autoFit: Fit to Picture | Keeps the shape the same size as the picture.

part CapsuleCollider2D = Collision Capsule 2D
in: Physics
about: A solid pill shape for a 2D character.
example: Use it on a 2D hero so they do not catch on edges.
also: Capsule Collider 2D | CapsuleCollider2D
basic: size direction isTrigger
field size: Size | How wide and tall the capsule is.
field direction: Standing or Lying | Whether the capsule stands up or lies on its side.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part EdgeCollider2D = Collision Line 2D
in: Physics
about: A solid line through points; it can let things jump up through it.
example: Use it for a thin ledge a 2D hero can jump up onto.
also: Edge Collider 2D | EdgeCollider2D
basic: oneWay isTrigger
field oneWay: Jump Through From Below | Things pass up through it but land on top of it.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part PolygonCollider2D = Collision Outline 2D
in: Physics
about: A solid shape with any outline you draw.
example: Use it for ramps, hills and odd-shaped rocks in 2D.
also: Polygon Collider 2D | PolygonCollider2D
basic: isTrigger offset
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).
field offset: Shift | Moves the shape away from the middle of the object.

part CompositeCollider2D = Collision Group 2D
in: Physics
about: Several simple 2D shapes joined into one solid shape.
example: Use it for a plus-sign platform made of two boxes.
also: Composite Collider 2D | CompositeCollider2D
basic: parts isTrigger
field parts: Shapes | The simple shapes that make up the whole.
field isTrigger: Detect Only | Things pass through it; it only notices when something enters or leaves (a trigger).

part TilemapCollider2D = Collision Tiles 2D
in: Physics
about: Makes the tiles of a tile map solid.
example: Use it so the player walks on the ground tiles of a 2D level.
also: Tilemap Collider 2D | TilemapCollider2D

part Joint3D = Connector
in: Physics
about: Ties this object to another one: a rope, a spring, a hinge or a slider.
example: Use it to hang a lamp on a chain or make a door swing on a hinge.
also: Joint 3D | Joint3D | Joint | Hinge | Spring
basic: mode connectedBody distance breakable
field mode: Kind | Distance, Spring, Pin (welded), Hinge (swings), Slider, Ball (turns any way) or Cone Twist (turns within a cone).
field connectedBody: Connected To | The other object. Empty ties it to a fixed point in the world.
field distance: Length | How far apart the two are kept, in metres.
field breakable: Can Break | The connection snaps when pulled hard enough.

part Joint2D = Connector 2D
in: Physics
about: Ties this 2D object to another one with a rope, a spring or a pin.
example: Use it to swing a 2D wrecking ball on a rope.
also: Joint 2D | Joint2D
basic: mode connectedBody distance breakable
field mode: Kind | Distance keeps them apart; Spring bounces; Pin welds them; Hinge lets it swing.
field connectedBody: Connected To | The other object. Empty ties it to a fixed point in the world.
field distance: Length | How far apart the two are kept.
field breakable: Can Break | The connection snaps when pulled hard enough.

part Buoyancy = Floats on Water
in: Physics
about: Makes a physics object float, bob and tilt on water.
example: Use it to make a barrel bob on the waves.
also: Buoyancy | Buoyancy (floats on Water)
basic: density fullness letTilt
field density: Heaviness | Lower numbers float higher; above 1 sinks.
field fullness: How Solid | How much of the shape counts as filled, from 0 to 1.
field letTilt: Can Tilt | Waves can rock it from side to side.

part WindDrag = Pushed by Wind
in: Physics
about: Lets the wind push this physics object.
example: Use it to blow leaves and boxes across a windy roof.
also: Wind Drag | WindDrag | Wind Drag (the wind pushes it)
basic: area strength
field area: Size Facing the Wind | How big the side facing the wind is. Bigger gets pushed more.
field strength: Strength | How strongly the wind pushes it.

part PhysicsSurface = Surface Material
in: Physics
about: Says what this object is made of, so it grips, bounces and weighs like the real thing.
example: Use it to make a floor icy or a ball rubbery.
also: Physics Surface | PhysicsSurface | Physics Material
basic: material massFromDensity
field material: Made Of | Ice, wood, rubber, metal and so on.
field massFromDensity: Weight from Size | Works out the weight from the size and the material.

part ConveyorBelt = Conveyor Belt
in: Physics
about: Carries things that rest on it in one direction.
example: Use it to move boxes along a factory belt.
also: ConveyorBelt | Conveyor
basic: direction speed
field direction: Direction | Which way things are carried.
field speed: Speed | How fast things are carried, in metres a second.

part ForceField = Push or Pull Field
in: Physics
about: Pulls in, pushes away or swirls physics bodies inside its reach.
example: Use it for a magnet that pulls coins or a blast that pushes crates.
also: Force Field | ForceField | Attractor | Repulsor
basic: mode radius strength
field mode: What It Does | Attract pulls in, Repel pushes out, Gravity Well pulls like a small planet, Swirl spins things around.
field radius: Reach | How far it works, in metres.
field strength: Strength | How hard it pushes or pulls.

part GravityZone = Gravity Area
in: Physics
about: An area with its own gravity: weaker, stronger or pointing another way.
example: Use it for a low-gravity moon room.
also: Gravity Zone | GravityZone
basic: size gravity
field size: Area Size | How big the area is, in metres.
field gravity: Gravity | Which way and how hard things fall inside.

part Turntable = Turning Platform
in: Physics
about: Turns round and round, carrying whatever stands on it.
example: Use it for a spinning stage or a rotating trap.
also: Turntable
basic: axis degreesPerSecond
field axis: Turns Around | Which axis it turns around.
field degreesPerSecond: Speed | How many degrees it turns every second.

part MovingPlatform = Moving Platform
in: Physics
about: Glides through up to four points, pausing at each, and carries anything standing on it.
example: Use it for a lift or a floating platform over lava.
also: Moving Platform | MovingPlatform | Elevator | Lift
basic: mode speed pause offset2
field mode: How It Moves | Ping Pong goes there and back; Loop goes round the points and starts again.
field speed: Speed | How fast it moves, in metres a second.
field pause: Wait at Each Stop | Seconds it waits at each point.
field offset2: Second Point | Where it moves to, compared with where it starts.

part Explosion = Explosion
in: Physics
about: Blasts nearby objects away and can hurt them.
example: Use it on a barrel that blows up when shot.
also: Explosion | Blast
basic: force radius damage onStart
field force: Push | How hard things are thrown. Light things fly farther than heavy ones.
field radius: Reach | How far the blast reaches, in metres.
field damage: Damage | How much health it takes from things it hits.
field onStart: Go Off at Start | Explodes as soon as the object appears.

part Breakable = Breakable Box
in: Physics
about: A box that breaks into smaller boxes when hit hard enough. The pieces vanish after a while.
example: Use it on a wooden crate that breaks when it falls.
also: Breakable
basic: breakSpeed pieces
field breakSpeed: Break Speed | How hard a hit (in metres a second) it takes to break.
field pieces: Pieces | How many pieces it breaks into.

part Destructible = Smashable Blocks
in: Physics
about: Lets blocks from Block Builder break into flying chunks; blocks with nothing under them can fall.
example: Use it so players can smash a block wall.
also: Destructible
basic: fractureChunks explosionForce collapseEnabled breakButton
field fractureChunks: Pieces | How many chunks it breaks into.
field explosionForce: Blast Strength | How hard the chunks fly apart.
field collapseEnabled: Can Collapse | Parts with nothing under them fall down.
field breakButton: Break Button | The button that breaks what the player aims at.

part DebrisEmitter = Debris Shower
in: Effects & Weather
about: Throws out small physics pieces, like rubble or sparks that bounce.
example: Use it to scatter rocks when a wall is hit.
also: Debris Emitter | DebrisEmitter
basic: count speed lifetime
field count: Pieces | How many pieces are thrown out.
field speed: Speed | How fast the pieces fly out.
field lifetime: Life (seconds) | How long each piece stays.
)PHYS2",

// ---- Characters & Movement (players, vehicles, computer characters and paths) -----------------------------------------
R"MOVE(
part PlayerController = Player Movement
in: Characters & Movement
about: Moves and turns the player with keyboard, mouse or gamepad, in first person, third person or both.
example: Use it to walk your hero around with WASD and look with the mouse.
also: Player Controller | PlayerController | Character Controller

part PlayerView = Player View Switch
in: Characters & Movement
about: Lets the player switch between looking through the eyes and seeing from behind.
example: Use it so V swaps between first and third person.
also: Player View | PlayerView
basic: allowToggle defaultView toggleKey
field allowToggle: Can Switch | The player may switch views with a key.
field defaultView: Starts In | The view the game starts with.
field toggleKey: Switch Key | The key that swaps the view.

part FirstPersonController = First Person Movement
in: Characters & Movement
about: Walk, run, jump and look around through the player's own eyes.
example: Use it for a game where you explore a house through your own eyes.
also: First Person Controller | FirstPersonController | FPS Controller

part ThirdPersonController = Third Person Movement
in: Characters & Movement
about: Walk, run and jump with the camera behind and above the player.
example: Use it for an adventure where you see your hero from behind.
also: Third Person Controller | ThirdPersonController

part CharacterController2D = 2D Movement
in: Characters & Movement
about: Runs and jumps a 2D character, side-on or seen from above.
example: Use it for a side-on platform game hero.
also: Character Controller 2D | CharacterController2D
basic: mode speed jumpForce maxJumps
field mode: View | Side-on (with gravity and jumps) or top-down (move in all four directions).
field speed: Walk Speed | How fast the character walks.
field jumpForce: Jump Strength | How high the character jumps.
field maxJumps: Jumps in the Air | 1 is a normal jump, 2 allows a double jump.

part CharacterController3D = Simple 3D Movement
in: Characters & Movement
about: Basic walk, run and jump for a 3D character, with few settings.
example: Use it for a quick test character that walks and jumps.
also: Character Controller 3D | CharacterController3D
basic: speed runSpeed jumpForce canJump
field speed: Walk Speed | How fast the character walks, in metres a second.
field runSpeed: Run Speed | How fast the character runs while the run key is held.
field jumpForce: Jump Strength | How high the character jumps.
field canJump: Can Jump | Untick to stop jumping.

part TopDownController = Top-Down Movement
in: Characters & Movement
about: Moves a 3D character seen from above, with the camera following.
example: Use it for a farm game seen from above.
also: Top Down Controller | Top Down Controller (3D) | TopDownController
basic: walkSpeed runSpeed rotateToFace cameraDistance
field walkSpeed: Walk Speed | How fast the character walks, in metres a second.
field runSpeed: Run Speed | How fast the character runs while the run key is held.
field rotateToFace: Turn to Face Movement | The character turns to face where it walks.
field cameraDistance: Camera Distance | How far above the character the camera stays.

part TopDownController2D = Top-Down Movement 2D
in: Characters & Movement
about: Moves a 2D character seen from above in eight directions, with an optional dash.
example: Use it for a 2D dungeon game seen from above.
also: Top Down Controller 2D | TopDownController2D
basic: speed runSpeed dashKey
field speed: Walk Speed | How fast the character walks.
field runSpeed: Run Speed | How fast the character runs while the run key is held.
field dashKey: Dash Key | The key for a quick burst of speed.

part FreeRoamController = Flying Camera Movement
in: Characters & Movement
about: Flies freely in every direction, with no gravity.
example: Use it for a spectator camera or a ghost that flies through walls.
also: Free Roam Controller | Free Roam (Fly) Controller | FreeRoamController | Fly Camera
basic: moveSpeed boostMultiplier mouseSensitivity
field moveSpeed: Speed | How fast it flies, in metres a second.
field boostMultiplier: Fast Mode | How many times faster it flies while the fast key is held.
field mouseSensitivity: Look Speed | How fast the view turns when the mouse moves.

part ClickToMoveController = Click to Move
in: Characters & Movement
about: The character walks to wherever you click.
example: Use it for a strategy or point-and-click adventure game.
also: Click To Move Controller | ClickToMoveController
basic: walkSpeed runSpeed usePathfinding followCamera
field walkSpeed: Walk Speed | How fast the character walks, in metres a second.
field runSpeed: Run Speed | How fast the character runs while the run key is held.
field usePathfinding: Walk Around Things | Finds a way around walls instead of walking straight.
field followCamera: Camera Follows | The camera follows the character.

part ThirdPersonShooterController = Over-the-Shoulder Shooter
in: Characters & Movement
about: Third person movement with aiming over the shoulder and shooting.
example: Use it for an action game where you aim past the hero's shoulder.
also: Third Person Shooter Controller | ThirdPersonShooterController
basic: walkSpeed runSpeed jumpForce fireRate
field walkSpeed: Walk Speed | How fast the character walks, in metres a second.
field runSpeed: Run Speed | How fast the character runs while the run key is held.
field jumpForce: Jump Strength | How high the character jumps.
field fireRate: Shots per Second | How many shots a second while firing.

part TopDownShooterController = Top-Down Shooter
in: Characters & Movement
about: Move from above and aim with the mouse or a stick, then shoot.
example: Use it for an arena game where you shoot waves of robots.
also: Top Down Shooter Controller | Top Down Shooter Controller (3D) | TopDownShooterController
basic: walkSpeed aimMode fireRate damage magazineSize
field walkSpeed: Walk Speed | How fast the character walks, in metres a second.
field aimMode: Aim With | The mouse, the direction you move, or automatic aim.
field fireRate: Shots per Second | How many shots a second while firing.
field damage: Damage | How much health each shot takes.
field magazineSize: Shots Before Reload | How many shots before reloading. 0 never reloads.

part Platformer25DController = Side-On 3D Platformer
in: Characters & Movement
about: A 3D character that runs and jumps side-on and can step between front and back lanes.
example: Use it for a 3D world seen from the side with lanes to switch between.
also: 2.5D Platformer Controller | Platformer25DController | 2.5D Controller
basic: walkSpeed runSpeed jumpForce maxJumps layerCount
field walkSpeed: Walk Speed | How fast the character walks, in metres a second.
field runSpeed: Run Speed | How fast the character runs while the run key is held.
field jumpForce: Jump Strength | How high the character jumps.
field maxJumps: Jumps in the Air | 1 is a normal jump, 2 allows a double jump.
field layerCount: Lanes | How many front-to-back lanes the character can step between.

part NPCController = Computer Character
in: Characters & Movement
about: A character the game controls: it can patrol, guard, follow or flee.
example: Use it for a guard who walks a patrol route round the castle.
also: NPC Controller | NPCController | NPC

part FollowTarget2D = Follow 2D
in: Characters & Movement
about: Moves this 2D object toward another object.
example: Use it for a 2D pet that follows the player.
also: Follow Target 2D | FollowTarget2D
basic: target speed stopDistance
field target: Follow | The object to move toward.
field speed: Speed | How fast it moves.
field stopDistance: Stop When This Close | It stops when it gets this close.

part Mover = Keep Moving
in: Characters & Movement
about: Moves the object in one direction at a steady speed while it is switched on.
example: Use it to scroll clouds across the sky.
also: Mover
basic: velocity space
field velocity: Speed and Direction | Which way and how fast it moves, in metres a second.
field space: Directions From | Local: the parent's directions. World: the scene's. Self: the object's own.

part Spinner = Keep Spinning
in: Characters & Movement
about: Turns the object at a steady speed. It does not push things it touches; use Turning Platform for that.
example: Use it to spin a coin or a windmill.
also: Spinner
basic: angularVelocity space
field angularVelocity: Spin Speed | Degrees a second around each axis.
field space: Directions From | The world's directions, or the object's own.

part Seat = Seat
in: Characters & Movement
about: A place a character can sit down, with the right pose.
example: Use it on a bench in the park.
also: Seat | Chair

part VehicleController = Car
in: Characters & Movement
about: Drives like a car: speed up, brake, steer, with bouncy wheels.
example: Use it for a racing car or a farm truck.
also: Vehicle Controller | Vehicle Controller (Car) | VehicleController
basic: rideHeight springStrength followCamera handbrakeKey
field rideHeight: Ride Height | How high the body sits above the ground.
field springStrength: Spring Stiffness | Higher makes the ride firmer and bounce less.
field followCamera: Camera Follows | The camera follows the car.
field handbrakeKey: Handbrake Key | The key that locks the back wheels for skids.

part VehicleController2D = Car 2D
in: Characters & Movement
about: Drives a 2D car seen from above or from the side.
example: Use it for a top-down racing game.
also: Vehicle Controller 2D | VehicleController2D
basic: acceleration maxSpeed turnSpeed grip
field acceleration: Speeding Up | How quickly it reaches top speed.
field maxSpeed: Top Speed | The fastest it can go.
field turnSpeed: Steering | How quickly it turns.
field grip: Grip | Lower values make it slide and drift.

part VehicleSeat = Driver's Seat
in: Characters & Movement
about: Lets a player get in, drive and get out with a key.
example: Use it so the player can press E to get into a car.
also: Vehicle Seat | VehicleSeat | Vehicle Seat (get in and drive)
basic: useRadius prompt enterKey
field useRadius: Reach | How close the player must be to get in, in metres.
field prompt: Message | The words shown when the player is close enough.
field enterKey: Get In Key | The key to get in and out.

part BoatController = Boat
in: Characters & Movement
about: Floats and drives on water, with a wake behind it.
example: Use it for a speedboat on a lake.
also: Boat Controller | BoatController | Boat Controller (floats and drives on water)
basic: maxSpeed enginePower turnRate isPlayer
field maxSpeed: Top Speed | The fastest it can go, in metres a second.
field enginePower: Engine Power | How hard the engine pushes.
field turnRate: Steering | How quickly it turns.
field isPlayer: Player Drives It | The player controls this boat with the keys.

)MOVE",
R"MOVE2(
part NavMeshSurface = Walkable Area
in: Characters & Movement
about: Works out where computer characters can walk in this level.
example: Use it once per level so guards can find their way around.
also: Nav Mesh Surface | NavMeshSurface | NavMesh | Navigation Mesh
basic: agentRadius agentHeight maxSlope bakeBeforePlay
field agentRadius: Character Width | How wide the walkers are, so they keep clear of walls.
field agentHeight: Character Height | How tall the walkers are, so they do not walk under low ceilings.
field maxSlope: Steepest Slope | The steepest hill they can walk up, in degrees.
field bakeBeforePlay: Work Out at Play | Works the walkable area out again each time you press Play.

part NavMeshAgent = Walker
in: Characters & Movement
about: Lets a computer character find its own way to a place, around walls and obstacles.
example: Use it so a guard walks around the furniture to reach the player.
also: Nav Mesh Agent | NavMeshAgent | Agent
basic: speed stoppingDistance radius driveAnimation
field speed: Speed | How fast it walks, in metres a second.
field stoppingDistance: Stop When This Close | It stops this far from where it is going.
field radius: Width | How much room it needs to get past things.
field driveAnimation: Play Walk Animation | Plays walk and run animations to match its speed.

part NavMeshObstacle = Walk-Around Obstacle
in: Characters & Movement
about: Something walkers go around, even when it moves.
example: Use it on a cart so villagers step around it.
also: Nav Mesh Obstacle | NavMeshObstacle
basic: shape size carve
field shape: Shape | Box or capsule.
field size: Size | How big it is.
field carve: Cut a Hole | Removes its space from the walkable area.

part NavMeshModifier = Walk Cost Marker
in: Characters & Movement
about: Marks ground as road, water or blocked, so walkers prefer or avoid it.
example: Use it so walkers keep to the path and avoid the pond.
also: Nav Mesh Modifier | NavMeshModifier
basic: area applyToChildren
field area: Ground Kind | A number: 0 walkable, 1 not walkable, 2 water, 3 road, 4 to 31 your own kinds.
field applyToChildren: Include Children | The objects inside this one get the same mark.

part NavMeshLink = Walk Shortcut
in: Characters & Movement
about: Connects two places walkers can jump, drop or climb between.
example: Use it so a guard can jump down from a balcony.
also: Nav Mesh Link | NavMeshLink | Off Mesh Link
basic: type startPoint endPoint bidirectional
field type: Kind | Jump (an arc), Drop (a fall) or Ladder (a straight climb).
field startPoint: Start | One end of the shortcut.
field endPoint: End | The other end of the shortcut.
field bidirectional: Both Ways | Walkers may use it in both directions.

part GridPathAgent2D = Grid Walker 2D
in: Characters & Movement
about: Moves a 2D character square by square, finding a way around blocked squares.
example: Use it for units in a tile-based strategy game.
also: Grid Path Agent 2D | Grid Path Agent (2D) | Grid Path Agent | GridPathAgent2D
basic: speed allowDiagonal useCosts
field speed: Speed | How fast it moves, in squares a second.
field allowDiagonal: Diagonal Steps | May step diagonally between squares.
field useCosts: Prefer Easy Ground | Avoids squares marked slow, like mud.

part GridCostLayer = Grid Ground Costs
in: Characters & Movement
about: Marks which tiles are quick or slow to walk over.
example: Use it so units prefer roads over mud.
also: Grid Movement Costs | GridCostLayer
basic: roadTile roadCost mudTile mudCost
field roadTile: Road Tile | The tile that counts as road.
field roadCost: Road Cost | How hard road is to cross. Lower is easier.
field mudTile: Mud Tile | The tile that counts as mud.
field mudCost: Mud Cost | How hard mud is to cross. Higher is harder.

part GridObstacle2D = Grid Blocker 2D
in: Characters & Movement
about: Blocks the grid squares under this object, so grid walkers go around.
example: Use it on a boulder in a tile-based game.
also: Grid Obstacle 2D | Grid Obstacle (2D) | Grid Obstacle | GridObstacle2D
basic: cellsWide cellsTall blocks
field cellsWide: Width in Squares | How many squares wide it blocks.
field cellsTall: Height in Squares | How many squares tall it blocks.
field blocks: Blocks | Untick to let walkers pass.

part BehaviorTreeRunner = Character Brain
in: Characters & Movement
about: Runs a decision tree that says what a computer character does: patrol, chase or attack.
example: Use it for a guard that patrols, then chases when it sees you.
also: Behavior Tree Runner | BehaviorTreeRunner | Behavior Tree | AI

part Spline = Curved Path
in: World & Terrain
about: A smooth curved line with handles you can drag.
example: Use it to plan the route of a road or a flying camera.
also: Spline | Curve | Path

part SplineFollower = Path Follower
in: Characters & Movement
about: Moves this object along a Curved Path.
example: Use it for a train that rides its tracks.
also: Spline Follower | SplineFollower

part SplineInstancer = Place Along a Path
in: World & Terrain
about: Places copies of an object along a Curved Path.
example: Use it to line a road with lamp posts.
also: Spline Instancer | SplineInstancer
)MOVE2",

// ---- Animation -------------------------------------------------------------------------------------------------------
R"ANIM(
part AnimStateMachine = Animation States
in: Animation
about: Decides which animation plays when: idle, walk, jump, and how one changes into the next.
example: Use it so your hero walks when moving and jumps when Space is pressed.
also: Animator (states + transitions) | AnimStateMachine | State Machine | Animation Graph

part Animator = Clip Player
in: Animation
about: Plays one recorded animation that moves, turns or sizes this object.
example: Use it to open a treasure chest lid with a recorded animation.
also: Clip Player (keyframes) | Keyframe Animator | Animator (keyframes)

part ModelAnimator = Model Animation Player
in: Animation
about: Plays the animations that came inside an imported model file.
example: Use it to play the run animation of a downloaded dragon model.
also: Model Animator | ModelAnimator

part AimIK = Point at Target
in: Animation
about: Bends a bone, like an arm or the spine, so it points at a target.
example: Use it so a guard's gun arm points at the player.
also: Aim IK | AimIK | Aim IK (point a bone at a target)

part IKTarget = Reach Target
in: Animation
about: A point a hand, a foot or the head reaches for.
example: Use it to make a hand rest on a door handle.
also: IK Target | IKTarget

part AimOffset = Aim Pose
in: Animation
about: Turns the spine, chest and arms toward where the player aims, with a kick when firing.
example: Use it so a soldier leans to aim up and down.
also: Aim Offset | AimOffset

part PoseCapture = Pose Saver
in: Animation
about: Saves the pose a character is in now as an animation clip.
example: Use it to save a waving pose you made by dragging hands.
also: Pose Capture | PoseCapture

part LookAtIK = Look At
in: Animation
about: Turns the head and eyes to follow something.
example: Use it so a shopkeeper watches the player walk past.
also: Look-At IK | LookAtIK | Look At IK | Head Look

part FootIK = Feet on Ground
in: Animation
about: Puts each foot flat on the ground, even on steps and slopes.
example: Use it so feet do not float above stairs.
also: Foot IK | FootIK | Foot Placement

part HumanoidRetarget = Use Built-In Animations
in: Animation
about: Lets an imported person model play the engine's built-in walk, run and jump animations.
example: Use it to make a downloaded character walk without making new animations.
also: Humanoid Retarget | HumanoidRetarget | Retarget

part LimbIK = Arm or Leg Reach
in: Animation
about: Bends an arm or a leg so the hand or foot reaches a point.
example: Use it so a hand grabs a ladder rung.
also: Limb IK | LimbIK | Two Bone IK

part ChainIK = Tail or Tentacle Reach
in: Animation
about: Bends a long chain of bones, like a tail or a tentacle, toward a point.
example: Use it to make a snake curl toward its food.
also: Chain IK | ChainIK

part LedgeHandsIK = Hands on Ledge
in: Animation
about: Puts both hands on the edge while a character hangs from a ledge.
example: Use it so a climber's hands grip the ledge they hang from.
also: Ledge Hands IK | LedgeHandsIK
basic: handSpread overEdge autoWire
field handSpread: Hand Spread | How far apart the two hands are, in metres.
field overEdge: Over the Edge | How far the fingers reach over the edge.
field autoWire: Set Up Arms | Finds the arms for you when the game starts.

part FullBodyIK = Whole Body Pose
in: Animation
about: Moves hands, feet and head to targets and lets the whole body follow.
example: Use it so a character leans and reaches for a high shelf.
also: Full Body IK | FullBodyIK

part HoldPrompt = Pick Up Prompt
in: Items, Stats & Quests
about: Shows "Press E to pick up" and lets the player pick up and drop objects.
example: Use it so the player can pick up a lantern and carry it.
also: Hold Prompt | HoldPrompt

part HoldableObject = Holdable Item
in: Items, Stats & Quests
about: Says where hands grip this object and how heavy it is to hold.
example: Use it on a crate so it is carried with both hands.
also: Holdable Object | HoldableObject

part ProceduralObjectHolding = Hold With Hands
in: Animation
about: Lets a character pick up and hold objects, with the hands placed on them.
example: Use it so a character carries a box with both hands.
also: Procedural Object Holding | ProceduralObjectHolding

part Ragdoll = Floppy Body
in: Animation
about: Makes a character's body go limp and fall with physics, and stumble, balance and get up.
example: Use it so an enemy falls down limp when defeated.
also: Ragdoll | Active Ragdoll
basic: mode strength limpOnDeath autoGetUp
field mode: Kind | Reactive: animated until pushed or hit. Powered: always moved by physics. Limp: falls freely.
field strength: Muscle Strength | How hard the body tries to keep its pose. 0 is fully limp.
field limpOnDeath: Go Limp When Defeated | The body falls limp when its health reaches 0.
field autoGetUp: Get Back Up | Stands up again after falling.

part TweenAnimation = Simple Motion
in: Animation
about: Moves, sizes, fades, shakes or bounces an object without any animation clip or code.
example: Use it to make a button bounce when clicked.
also: Tween Animation | TweenAnimation | Tween

part UIAnimation = Screen Motion
in: Screen & Menus (UI)
about: Fades, slides, pops or pulses a screen item.
example: Use it to slide a menu in from the side.
also: UI Animation | UIAnimation

part SequencePlayer = Cutscene Player
in: Animation
about: Plays a cutscene made in the Cutscenes window.
example: Use it to play the opening scene when the level starts.
also: Sequence Player | SequencePlayer | Sequence Player (cutscene) | Timeline
part RootMotion = Move With Animation
in: Animation
about: Moves the whole object by the distance its walk animation steps, so feet do not slide.
example: Use it so a character walks exactly as far as its walk cycle steps.
also: Root Motion | RootMotion | Apply Root Motion
)ANIM",

// ---- Sound, Effects & Weather, World & Terrain -----------------------------------------------------------------------
R"WORLD(
part AudioSource = Sound Player
in: Sound
about: Plays a sound from this object, louder when you are close.
example: Use it to play footsteps, a door creak or a waterfall.
also: Audio Source | AudioSource | Sound Source
basic: clipPath volume loop playOnAwake spatial
field clipPath: Sound File | The sound to play.
field volume: Volume | How loud it is. 1 is full volume.
field loop: Repeat | Starts again when it ends, for music and background sounds.
field playOnAwake: Play at Start | Plays as soon as the object appears.
field spatial: Sounds From Here | Louder when close and comes from this side. Untick for music.
field pitch: Pitch | Higher numbers sound higher and faster.
field minDistance: Full Volume Within | Closer than this, the sound is at full volume.
field maxDistance: Heard Up To | Farther than this, the sound cannot be heard.

part MusicPlayer = Music Player
in: Sound
about: Plays a list of music tracks, one after another, with smooth fades.
example: Use it to play calm music in town and change it for battles.
also: Music Player | MusicPlayer
basic: playOnStart shuffle loopPlaylist volume
field playOnStart: Play at Start | Starts the music when the scene starts.
field shuffle: Shuffle | Plays the tracks in a random order.
field loopPlaylist: Repeat List | Starts the list again after the last track.
field volume: Volume | How loud the music is. 1 is full volume.

part WindAmbience = Wind Sound
in: Sound
about: Plays the sound of the wind, louder when the wind is strong.
example: Use it for a howling wind on a mountain top.
also: Wind Sound | WindAmbience
basic: volume fullAt
field volume: Volume | How loud the wind sound is at its loudest.
field fullAt: Loudest At | How strong the wind must be for full volume.

part WindZone = Wind Area
in: Effects & Weather
about: Makes wind that sways plants, flaps flags and pushes light objects.
example: Use it for a gusty storm over a field of grass.
also: Wind Zone | WindZone | Wind
basic: mode direction strength gustAmount
field mode: Shape | Everywhere, in one direction, or blowing out from a point.
field direction: Direction | Which way the wind blows.
field strength: Strength | How strong the wind is.
field gustAmount: Gusts | How much the wind comes and goes in gusts.

part WindSway = Sways in Wind
in: Effects & Weather
about: Makes this object bend and flutter in the wind.
example: Use it on trees, grass and flags.
also: Wind Sway | WindSway
basic: amount stiffness flutter
field amount: Sway Amount | How far it bends in the wind.
field stiffness: Stiffness | Higher numbers bend less.
field flutter: Flutter | Small fast shaking, like leaves.

part DayNightCycle = Day and Night
in: Effects & Weather
about: Moves the sun across the sky and changes the light from day to night.
example: Use it so your town gets dark and lamps glow at night.
also: Day / Night Cycle | DayNightCycle | Time of Day
basic: dayLengthSeconds time paused
field dayLengthSeconds: Day Length | How many real seconds a whole day lasts.
field time: Time of Day | Where in the day it starts: 0 is midnight, 0.5 is noon.
field paused: Stop the Clock | Keeps the time of day where it is.

part Water = Water
in: World & Terrain
about: A water surface with waves, colour and floating physics.
example: Use it for a lake, a river or the open sea.
also: Water | Ocean | Lake
basic: size waveHeight color style
field size: Size | How big the water is, in metres.
field waveHeight: Wave Height | How tall the waves are, in metres.
field color: Colour | The colour of the water.
field style: Kind of Water | Classic rolling waves, Ocean waves with sharp tops that floating things follow, or a calm lake.

part Volume = Area Effect
in: Game Rules (No-Code)
about: An invisible box that does something to whatever enters it.
example: Use it for a respawn point, a deadly pit, an updraft or an echoing cave.
also: Volume | Zone
row Volume: Checkpoint (respawn point) => Respawn Point Area
row Volume: Kill (respawn / destroy) => Danger Area
row Volume: Force (wind, updraft, current) => Push Area
row Volume: Atmosphere (fog + vignette zone) => Fog Area
row Volume: Ambience (sound zone) => Background Sound Area
row Volume: Reverb (room echo) => Echo Area
basic: kind shape size activatorTag
field kind: What It Does | Respawn point, danger, push, fog, background sound or echo.
field shape: Shape | Box or ball.
field size: Size | How big the area is, in metres.
field activatorTag: Only For Tag | Only objects with this tag set it off. Empty means anything.

part Terrain = Landscape
in: World & Terrain
about: Hills, valleys and painted ground you can shape with brushes.
example: Use it to build a grassy valley with a mountain behind.
also: Terrain | Landscape

part TerrainDigger = Landscape Digger
in: World & Terrain
about: Lets the player dig holes and raise ground in a Landscape while playing.
example: Use it for a shovel that digs into the hillside.
also: Terrain Digger | TerrainDigger

part VoxelTerrain = Block World
in: World & Terrain
about: Ground made of small blocks that the player can dig and build.
example: Use it for a cave you can dig your way through.
also: Voxel Terrain | Voxel Terrain (diggable) | VoxelTerrain

part VoxelDigger = Block World Digger
in: World & Terrain
about: Lets the player dig into or add to a Block World.
example: Use it for a pickaxe that removes blocks.
also: Voxel Digger | VoxelDigger

part WorldStreamer = Big World Loader
in: World & Terrain
about: Loads and unloads parts of a big world as the player moves, so it runs smoothly.
example: Use it for an open world too big to load at once.
also: World Streamer | World Streamer (partition) | WorldStreamer | World Partition | Streaming

part Tilemap = Tile Map
in: World & Terrain
about: A grid of square tiles you paint to make 2D levels.
example: Use it to paint the ground, walls and water of a 2D level.
also: Tilemap | Tile Map

part BlockBuilder = Block Builder
in: Game Rules (No-Code)
about: Lets the player place and remove blocks while playing.
example: Use it for a building game where you stack blocks.
also: Block Builder | Block Builder (voxel) | BlockBuilder

part BuildMode = Build Mode
in: Game Rules (No-Code)
about: Lets players place, move and wire up objects while playing.
example: Use it for a game where players build their own traps.
also: Build Mode | Build Mode (players build + wire) | Build Mode (players build) | BuildMode

part Buildable = Player-Editable
in: Game Rules (No-Code)
about: Marks an object that players may place, move or remove in Build Mode.
example: Use it on fences and doors that players may place.
also: Buildable | Buildable (players may edit)
basic: buildId editable
field buildId: Build Name | The name this piece has in the build menu.
field editable: Players May Change It | Players may move or remove it in Build Mode.

part StructureBuilder = Base Builder
in: Game Rules (No-Code)
about: Lets players build walls, floors and roofs that snap together.
example: Use it for a survival game where players build a shelter.
also: Structure Builder | StructureBuilder
part VoxelDebris = Dug-Up Chunk
in: World & Terrain
about: A loose lump of dug ground that falls and settles, then goes back into the terrain or the digger's store.
example: The engine adds it when a Block World Digger digs; you do not add it by hand.
also: Voxel Debris | VoxelDebris
)WORLD",

// ---- Screen & Menus (UI), part 1: the screen and the everyday pieces -------------------------------------------------
R"UI1(
part Canvas = Screen
in: Screen & Menus (UI)
about: The flat layer that buttons, text and bars sit on, drawn over the game.
example: Use it as the holder for your main menu or health bar.
also: Canvas | UI Canvas
basic: scaleMode referenceResolution visible opacity
field scaleMode: Fit to Window | How the screen grows and shrinks with the window size.
field referenceResolution: Designed For Size | The window size you designed the screen for.
field referenceDpi: Pixels Per Inch | With Constant Physical Size: how many of your pixels make one inch (160 is a phone's dp).
field visible: Show | Untick to hide the whole screen.
field opacity: See-Through | 1 is solid, 0 is invisible.

part UIPanel = Box
in: Screen & Menus (UI)
about: A coloured rectangle behind other screen pieces.
example: Use it as the background of a menu or a dialogue box.
also: UI Panel | UIPanel | Panel
basic: position size color cornerRadius
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.
field color: Colour | The fill colour.
field cornerRadius: Round Corners | How round the corners are. 0 is square.

part UIButton = Button
in: Screen & Menus (UI)
about: Something the player clicks or taps to make something happen.
example: Use it for Play, Settings and Quit buttons.
also: UI Button | UIButton
basic: label position size color clickFunction
field label: Words | The words on the button.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.
field color: Colour | The colour of the button.
field clickFunction: When Clicked | What happens when it is clicked: the function to run.

part UIImage = Screen Picture
in: Screen & Menus (UI)
about: Shows a picture on the screen.
example: Use it for a logo, an icon or a heart for each life.
also: UI Image | UIImage | Image
basic: texture position size color
field texture: Picture | The picture file to show.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.
field color: Tint | A colour mixed over the picture.

part UIRawImage = Scrolling Picture
in: Screen & Menus (UI)
about: Shows part of a picture, repeated or scrolling, on the screen.
example: Use it for a moving starfield behind a menu.
also: UI Raw Image | UI Raw Image (tile / scroll a texture) | UIRawImage
basic: texture position size scroll
field texture: Picture | The picture file to show.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.
field scroll: Scroll Speed | How fast the picture slides, each second.

part UISlider = Slider
in: Screen & Menus (UI)
about: A bar with a handle the player drags to pick a number.
example: Use it for a volume setting.
also: UI Slider | UISlider
basic: value minValue maxValue position size
field value: Value | The number it starts at.
field minValue: Lowest | The number at the left end.
field maxValue: Highest | The number at the right end.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.

part UIRangeSlider = Two-Handle Slider
in: Screen & Menus (UI)
about: A slider with two handles, to pick a low and a high number.
example: Use it for a price filter from 10 to 50 coins.
also: UI Range Slider | UI Range Slider (two handles) | UIRangeSlider
basic: minValue maxValue low high
field minValue: Lowest | The number at the left end.
field maxValue: Highest | The number at the right end.
field low: Low Handle | Where the left handle starts.
field high: High Handle | Where the right handle starts.

part UIToggle = Tick Box
in: Screen & Menus (UI)
about: A box or switch the player turns on and off.
example: Use it for "Show subtitles" in a settings menu.
also: UI Toggle | UIToggle | Checkbox | Toggle
basic: label on style position
field label: Words | The words next to the box.
field on: Ticked | Whether it starts ticked.
field style: Look | A tick box, a sliding switch or a round choice.
field position: Position | Where it sits on the screen.

part UIProgressBar = Bar
in: Screen & Menus (UI)
about: A bar that fills up to show health, loading or progress.
example: Use it for a health bar that empties when hurt.
also: UI Progress Bar | UIProgressBar | Progress Bar | Health Bar
basic: value fill background position size
field value: Fill Amount | How full it is, from 0 (empty) to 1 (full).
field fill: Fill Colour | The colour of the filled part.
field background: Empty Colour | The colour of the empty part.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.

part UIRadialProgress = Ring Bar
in: Screen & Menus (UI)
about: A ring that fills up around, like a clock hand.
example: Use it for a cooldown timer on a spell.
also: UI Radial Progress | UIRadialProgress
basic: value thickness fill
field value: Fill Amount | How full it is, from 0 (empty) to 1 (full).
field thickness: Ring Width | How thick the ring is.
field fill: Fill Colour | The colour of the filled part.

part UIInputField = Text Box
in: Screen & Menus (UI)
about: A box the player types words into.
example: Use it for typing a player name.
also: UI Input Field | UIInputField | Input Field | Text Field
basic: placeholder text maxLength position
field placeholder: Hint | Grey words shown while the box is empty.
field text: Starting Words | The words already in the box.
field maxLength: Longest | The most letters the player may type.
field position: Position | Where it sits on the screen.

part UIStepper = Number Picker
in: Screen & Menus (UI)
about: A number with minus and plus buttons.
example: Use it to pick how many players will play.
also: UI Stepper | UIStepper
basic: value minValue maxValue step
field value: Value | The number it starts at.
field minValue: Lowest | The smallest number allowed.
field maxValue: Highest | The biggest number allowed.
field step: Step | How much each click adds or takes away.

part UIDropdown = Drop-Down List
in: Screen & Menus (UI)
about: A box that opens a list of choices.
example: Use it to pick a screen size in settings.
also: UI Dropdown | UIDropdown | Dropdown
basic: value placeholder position size
field value: Chosen | Which choice is picked when it starts (0 is the first).
field placeholder: Hint | The words shown when nothing is chosen.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.

part UIRating = Star Rating
in: Screen & Menus (UI)
about: A row of stars the player taps to give a score.
example: Use it to let players rate a level from one to five stars.
also: UI Rating | UIRating
basic: count value allowHalf
field count: Stars | How many stars there are.
field value: Score | How many stars are filled at the start.
field allowHalf: Half Stars | Allow half stars.

part UIScrollView = Scrolling Area
in: Screen & Menus (UI)
about: An area the player scrolls to see more than fits.
example: Use it for a long list of levels.
also: UI Scroll View | UIScrollView | Scroll View
basic: axis position size
field axis: Scroll Direction | Up and down, sideways, or both.
field position: Position | Where it sits on the screen.
field size: Size | How wide and tall it is.

part UILayoutGroup = Auto Arrange
in: Screen & Menus (UI)
about: Lines up the pieces inside it in a row, a column or a grid.
example: Use it to stack menu buttons neatly.
also: UI Layout Group | UILayoutGroup | Layout Group
basic: direction spacing padding columns
field direction: Direction | A column, a row, a grid, or a stretchy row or column.
field spacing: Gap | Space between the pieces.
field padding: Edge Space | Space between the edge and the pieces.
field columns: Columns | How many pieces in each row of a grid.

part UIFrame = Screen Position Frame
in: Screen & Menus (UI)
about: Pins a screen piece to an edge or corner so it stays put when the window changes size.
example: Use it to keep the score in the top right corner.
also: UI Frame | UI Frame (anchors + pivot) | UIFrame
basic: anchorMin anchorMax pivot
field anchorMin: Pin (lower corner) | Which part of the parent the lower corner sticks to, from 0 to 1.
field anchorMax: Pin (upper corner) | Which part of the parent the upper corner sticks to, from 0 to 1.
field pivot: Turn Point | The point it turns and grows around.

part UIFlexItem = Stretch Rules
in: Screen & Menus (UI)
about: Says how much a piece grows or shrinks inside Auto Arrange.
example: Use it so a search box takes the space left in a bar.
also: UI Flex Item | UI Flex Item (grow / shrink) | UIFlexItem
basic: grow shrink baseSize
field grow: Grow | How much spare room it takes, compared with the others.
field shrink: Shrink | How much it gives up when space is short.
field baseSize: Starting Size | Its size before growing or shrinking.

part UIMask = Clip Inside
in: Screen & Menus (UI)
about: Hides anything inside it that sticks out past its edges.
example: Use it so a scrolling list does not draw outside its box.
also: UI Mask | UI Mask (clip children) | UIMask
basic: showGraphic
field showGraphic: Show Own Picture | Draw this piece's own picture too, not only clip.

part UISafeArea = Safe Area
in: Screen & Menus (UI)
about: Keeps screen pieces clear of phone notches and rounded corners.
example: Use it so the pause button is not hidden under a phone's camera.
also: UI Safe Area | UISafeArea
basic: left top right bottom
field left: Left | Keep clear of the left edge.
field top: Top | Keep clear of the top edge.
field right: Right | Keep clear of the right edge.
field bottom: Bottom | Keep clear of the bottom edge.

part UIAspectRatio = Keep Shape
in: Screen & Menus (UI)
about: Keeps a screen piece the same shape when the window changes size.
example: Use it to keep a square map square.
also: UI Aspect Ratio | UI Aspect Ratio (keeps a shape) | UIAspectRatio
basic: ratio mode
field ratio: Width to Height | Width divided by height: 1 is a square, 2 is twice as wide.
field mode: Fit By | Which side sets the size.

part EventSystem = Click Handler
in: Screen & Menus (UI)
about: Passes clicks, taps and keys to the screen pieces. Each screen needs one.
example: Use it once per scene so buttons react to clicks.
also: Event System | EventSystem
basic: navigation blockWorldClicks
field navigation: Keys and Gamepad | Lets the player move between buttons with keys or a gamepad.
field blockWorldClicks: Stop Clicks Behind | A click on a button does not also click the world behind it.
field minTouchTarget: Finger Target Size | A small button still takes a finger this close (in dp, 1/160 inch).

part UIDocument = Screen From File
in: Screen & Menus (UI)
about: Builds a whole screen from a written layout.
example: Use it to load a settings menu written as text.
also: UI Document | UIDocument
basic: markup
field markup: Layout Text | The written layout of the screen.

part UITheme = Screen Style
in: Screen & Menus (UI)
about: The colours, corners and shadows every screen piece uses.
example: Use it to give all your menus the same dark blue look.
also: UI Theme | UI Theme (colors, radius, shadow) | UITheme | Theme
basic: preset accent panel text cornerRadius
field preset: Starting Style | A ready-made style to start from.
field accent: Highlight Colour | The colour of important things, like the main button.
field panel: Box Colour | The colour of boxes and backgrounds.
field text: Text Colour | The colour of words.
field cornerRadius: Round Corners | How round the corners are. 0 is square.

part UIStyleVariant = Style Role
in: Screen & Menus (UI)
about: Gives one screen piece a role in the Screen Style, like "danger" or "main button".
example: Use it to colour the Quit button red.
also: UI Style Variant | UI Style Variant (theme role) | UIStyleVariant
basic: variant style
field variant: Role | Which part of the style this piece uses.
field style: Look | A different look for this piece.
)UI1",

// ---- Screen & Menus (UI), part 2: game screens, app pieces and links to game values ---------------------------------
R"UI2(
part Crosshair = Aim Mark
in: Screen & Menus (UI)
about: A mark in the middle of the screen that shows where you aim.
example: Use it for a cross or a dot in a shooting game.
also: Crosshair | Reticle
basic: color thickness gap dot
field color: Colour | The colour of the mark.
field thickness: Line Width | How thick the lines are.
field gap: Gap | The empty space in the middle.
field dot: Dot | Shows a dot in the middle.

part LoadingScreen = Loading Screen
in: Screen & Menus (UI)
about: Shown while the next scene loads, with a bar, tips and a logo.
example: Use it between levels with a tip like "Press Shift to run".
also: Loading Screen | LoadingScreen
basic: targetScene title showBar backgroundColor
field targetScene: Scene to Load | The scene it loads.
field title: Title | The big words at the top.
field showBar: Show Bar | Shows a bar that fills as it loads.
field backgroundColor: Background Colour | The colour behind everything.

part PauseMenu = Pause Menu
in: Screen & Menus (UI)
about: A ready-made menu that pauses the game, with Resume, Settings and Quit.
example: Use it so Esc pauses the game and opens a menu.
also: Pause Menu | PauseMenu

part VirtualJoystick = Touch Stick
in: Screen & Menus (UI)
about: An on-screen stick for phones and tablets.
example: Use it to walk the player with your thumb on a phone.
also: Virtual Joystick | VirtualJoystick
basic: action floating onlyOnTouch
field action: Controls | Which control the stick moves, like Move or Look.
field floating: Appears Where You Touch | The stick appears where the thumb first touches.
field onlyOnTouch: Only on Touch Screens | Hidden on computers with no touch screen.

part TouchDPad = Touch Arrows
in: Screen & Menus (UI)
about: On-screen arrow buttons for phones and tablets.
example: Use it to move a 2D hero on a phone.
also: D-Pad | TouchDPad | Touch D-Pad
basic: action diagonals onlyOnTouch
field action: Controls | Which control the arrows press.
field diagonals: Diagonals | Allow pressing two arrows at once.
field onlyOnTouch: Only on Touch Screens | Hidden on computers with no touch screen.

part TouchButton = Touch Button
in: Screen & Menus (UI)
about: An on-screen button for phones and tablets.
example: Use it for a Jump button on a phone.
also: Touch Button | TouchButton
basic: action label onlyOnTouch
field action: Controls | Which control the button presses, like Jump.
field label: Words | The words on the button.
field onlyOnTouch: Only on Touch Screens | Hidden on computers with no touch screen.

part UIKeybindField = Key Chooser
in: Screen & Menus (UI)
about: Lets the player choose which key does an action.
example: Use it in settings so players can change the jump key.
also: UI Keybind Field | UIKeybindField
basic: action key defaultKey
field action: Action | Which action the key is for.
field key: Key | The key it uses now.
field defaultKey: Default Key | The key it goes back to on reset.

part UIDraggable = Draggable Screen Piece
in: Screen & Menus (UI)
about: Lets the player drag this screen piece with the mouse or a finger.
example: Use it for items the player drags between bag slots.
also: UI Draggable | UIDraggable
basic: returnToStart snapToSlot axis
field returnToStart: Go Back if Dropped Outside | Returns to where it was when not dropped on a target.
field snapToSlot: Snap Into Slots | Jumps neatly into the slot it is dropped on.
field axis: Drag Direction | Free, sideways only, or up and down only.

part UIDropTarget = Drop Spot
in: Screen & Menus (UI)
about: A place on the screen where dragged pieces can be dropped.
example: Use it for the slots of a bag.
also: UI Drop Target | UIDropTarget

part UIListView = List
in: Screen & Menus (UI)
about: A scrolling list of rows made from your data.
example: Use it for a list of saved games.
also: UI List View | UIListView | List View

part UITabs = Tabs
in: Screen & Menus (UI)
about: Tabs along the top that switch between pages.
example: Use it for Sound, Picture and Controls pages in settings.
also: UI Tabs | UITabs

part UIModal = Pop-Up Window
in: Screen & Menus (UI)
about: A window in front of everything that asks the player something.
example: Use it to ask "Quit without saving?".
also: UI Modal | UI Modal (dialog) | UIModal | Dialog

part UIToast = Short Message
in: Screen & Menus (UI)
about: A short message that pops up for a moment and fades away.
example: Use it to say "Game saved".
also: UI Toast | UIToast | Toast | Notification

part UIContextMenu = Right-Click Menu
in: Screen & Menus (UI)
about: A small menu that opens with a right-click or a long press.
example: Use it to offer Use and Drop on an item.
also: UI Context Menu | UI Context Menu (right-click) | UIContextMenu

part UISearchBar = Search Box
in: Screen & Menus (UI)
about: A text box for searching a list.
example: Use it to find an item in a long shop list.
also: UI Search Bar | UISearchBar
basic: placeholder caseSensitive
field placeholder: Hint | Grey words shown while the box is empty.
field caseSensitive: Match Capitals | Capital and small letters count as different.

part UIDateTimePicker = Date and Time Picker
in: Screen & Menus (UI)
about: Lets the player pick a date and, if you like, a time.
example: Use it for a birthday in a profile screen.
also: UI Date and Time | UIDateTimePicker
basic: year month day showTime
field year: Year | The year it starts on.
field month: Month | The month it starts on.
field day: Day | The day it starts on.
field showTime: Pick a Time Too | Also lets the player pick hours and minutes.

part UIFilePicker = File Picker
in: Screen & Menus (UI)
about: Lets the player choose a file from a folder.
example: Use it to load a custom level file.
also: UI File Picker | UIFilePicker
basic: root showHidden
field root: Start Folder | The folder it opens in.
field showHidden: Show Hidden Files | Also lists files the computer normally hides.

part UIColorPicker = Colour Picker
in: Screen & Menus (UI)
about: Lets the player pick a colour.
example: Use it so players choose their car's paint.
also: UI Color Picker | UIColorPicker | Color Picker

part UIColorSquare = Colour Square
in: Screen & Menus (UI)
about: The square of shades inside a Colour Picker.
example: Use it inside a colour picker you build yourself.
also: UI Color Square | UIColorSquare
basic: hue sat brightness
field hue: Colour | Which colour: red, yellow, green, blue and around.
field sat: Strength | 0 is grey, 1 is the strongest colour.
field brightness: Brightness | 0 is black, 1 is full brightness.

part UIAccordion = Fold-Out Sections
in: Screen & Menus (UI)
about: Sections that open and close when their title is clicked.
example: Use it for a help screen with one section per topic.
also: UI Accordion | UIAccordion
basic: allowMultiple value
field allowMultiple: Several Open | Several sections may be open at once.
field value: Open Section | Which section starts open.

part UIBreadcrumbs = Path Trail
in: Screen & Menus (UI)
about: Shows where you are, like Home > Shop > Swords, and lets you click back.
example: Use it at the top of a menu with many pages.
also: UI Breadcrumbs | UIBreadcrumbs
basic: pathText
field pathText: Path | The pages to show, separated by slashes.

part UIPagination = Page Numbers
in: Screen & Menus (UI)
about: Page numbers with next and previous buttons.
example: Use it for a list of levels split into pages.
also: UI Pagination | UIPagination
basic: page pageCount pageSize
field page: Page | The page it starts on.
field pageCount: Pages | How many pages there are.
field pageSize: Per Page | How many items fit on each page.

part UISkeleton = Loading Placeholder
in: Screen & Menus (UI)
about: Grey shapes that shimmer while something is still loading.
example: Use it while a leaderboard downloads.
also: UI Skeleton | UISkeleton
basic: loading lines
field loading: Showing | Shows the shimmer while ticked.
field lines: Lines | How many grey lines to show.

part UIBottomSheet = Slide-Up Panel
in: Screen & Menus (UI)
about: A panel that slides up from the bottom of the screen.
example: Use it for a shop on a phone game.
also: UI Bottom Sheet | UIBottomSheet
basic: open title closeOnBackdrop
field open: Open | Whether it starts open.
field title: Title | The words at the top of the panel.
field closeOnBackdrop: Close by Tapping Outside | Tapping outside the panel closes it.

part UIMenuBar = Menu Bar
in: Screen & Menus (UI)
about: A row of menus along the top, like File and Edit.
example: Use it for a level editor inside your game.
also: UI Menu Bar | UIMenuBar
basic: menus
field menus: Menus | The menus and their items.

part UIToolbar = Tool Bar
in: Screen & Menus (UI)
about: A row of buttons for tools.
example: Use it for brush, eraser and fill in a drawing game.
also: UI Toolbar | UIToolbar
basic: items showLabels
field items: Buttons | The buttons and their names.
field showLabels: Show Words | Shows words under the icons.

part UITreeView = Tree List
in: Screen & Menus (UI)
about: A list with rows that open to show rows inside them.
example: Use it for a list of folders and files.
also: UI Tree View | UITreeView
basic: nodes
field nodes: Rows | The rows and the rows inside them.

part UIDataTable = Table
in: Screen & Menus (UI)
about: Rows and columns of information, sortable by clicking a column.
example: Use it for a high score table.
also: UI Data Table | UIDataTable
basic: columns rows sortable
field columns: Columns | The column titles.
field rows: Rows | The rows of information.
field sortable: Sort by Clicking | Clicking a column title sorts by it.

part UIWizard = Step-by-Step Pages
in: Screen & Menus (UI)
about: Pages shown one after another with Next and Back buttons.
example: Use it for a character creator: name, then looks, then class.
also: UI Wizard | UIWizard
basic: steps showButtons
field steps: Steps | The name of each page.
field showButtons: Next and Back Buttons | Shows the buttons to move between pages.

part UIFormGroup = Form
in: Screen & Menus (UI)
about: A set of labelled boxes to fill in, with a Submit button.
example: Use it for a sign-up screen.
also: UI Form Group | UIFormGroup
basic: fields submitLabel
field fields: Boxes | The boxes to fill in and their labels.
field submitLabel: Submit Words | The words on the Submit button.

part UIInputValidator = Text Rules
in: Screen & Menus (UI)
about: Checks what the player typed into a Text Box and says what is wrong.
example: Use it so a name must be 3 to 12 letters.
also: UI Input Validator | UI Input Validator (rules for an input field) | UIInputValidator
basic: kind required minLength maxLength message
field kind: Must Be | Any text, a number, an email address and so on.
field required: Must Fill In | The box may not be left empty.
field minLength: Shortest | The fewest letters allowed.
field maxLength: Longest | The most letters allowed.
field message: Message | What to say when the text breaks the rules.
)UI2",

// ---- Screen & Menus (UI), part 3: game displays and links to game values ---------------------------------------------
R"UI3(
part UIBind = Link to Value
in: Screen & Menus (UI)
about: Links a slider, tick box or text box to a game value, so changing one changes the other.
example: Use it so the volume slider changes the saved volume value.
also: UI Bind | UI Bind (widget <-> variable) | UIBind
basic: mode var
field mode: Direction | Screen to value, value to screen, or both ways.
field var: Value Name | The name of the game value to link to.

part UITextBind = Show a Value
in: Screen & Menus (UI)
about: Shows a game value, like the score, as text.
example: Use it to show "Coins: 12" in the corner.
also: UI Text Bind | UI Text Bind (show a variable) | UITextBind

part UIBarBind = Value Bar Link
in: Screen & Menus (UI)
about: Fills a Bar from a game value, like health out of 100.
example: Use it so the health bar follows the player's health.
also: UI Bar Bind | UI Bar Bind (var -> progress bar) | UIBarBind

part UIVisibleIf = Show When
in: Screen & Menus (UI)
about: Shows or hides a screen piece depending on a game value.
example: Use it to show "Low health!" only when health is under 20.
also: UI Visible If | UI Visible If (show from a condition) | UIVisibleIf
basic: condition invert
field condition: When | The rule, like health < 20.
field invert: Opposite | Hide when the rule is true instead.

part UIListBind = List From Values
in: Screen & Menus (UI)
about: Fills a List from a list of game values.
example: Use it to show the names of every player in the room.
also: UI List Bind | UI List Bind (array -> list) | UIListBind
basic: var format emptyText
field var: List Name | The name of the game list to show.
field format: Row Text | How each row is written.
field emptyText: When Empty | What to show when the list is empty.

part UIHotReload = Live Reload
in: Tools & Advanced
about: Rebuilds a screen from its layout file whenever the file changes.
example: Use it while you tweak a menu's layout file.
also: UI Hot Reload | UI Hot Reload (watch a UI file) | UIHotReload
basic: file interval
field file: Layout File | The file to watch.
field interval: Check Every | How many seconds between checks.

part UIFocusHint = Key Order
in: Screen & Menus (UI)
about: Says which piece the Tab key, arrows or gamepad move to next.
example: Use it so the gamepad moves from Play down to Settings.
also: UI Focus Hint | UI Focus Hint (tab order, links) | UIFocusHint
basic: tabIndex up down
field tabIndex: Tab Order | Pieces with a lower number are reached first with Tab.
field up: Up Goes To | The piece reached by pressing up.
field down: Down Goes To | The piece reached by pressing down.

part UIRichLinks = Clickable Links in Text
in: Screen & Menus (UI)
about: Makes words in [brackets] clickable inside text.
example: Use it for "Read the [rules]" in a help screen.
also: UI Rich Links | UI Rich Links (clickable [url] text) | UIRichLinks
basic: fireEvent
field fireEvent: Send a Message | Clicking a link sends a message your scripts can answer.

part UIRadialMenu = Wheel Menu
in: Screen & Menus (UI)
about: A ring of choices that opens around the middle of the screen.
example: Use it to pick a weapon while holding Q.
also: UI Radial Menu | UIRadialMenu | Weapon Wheel
basic: items openKey holdToOpen
field items: Choices | The choices around the ring.
field openKey: Open Key | The key that opens the wheel.
field holdToOpen: Hold to Open | The wheel stays open only while the key is held.

part UIKillFeed = Defeat List
in: Screen & Menus (UI)
about: A short list in the corner of who defeated whom.
example: Use it in a team game to show recent defeats.
also: UI Kill Feed | UIKillFeed | Kill Feed
basic: maxEntries lifetime
field maxEntries: Rows | The most rows shown at once.
field lifetime: Stays For | How many seconds each row stays.

part UIAmmoCounter = Ammo Count
in: Screen & Menus (UI)
about: Shows how many shots are left in the weapon and in the bag.
example: Use it to show 12 / 48 under the aim mark.
also: UI Ammo Counter | UIAmmoCounter
basic: weapon showReserve showPips
field weapon: Weapon | The weapon whose shots it counts.
field showReserve: Show Spare Ammo | Also shows the shots carried but not loaded.
field showPips: Show Dots | Shows one small dot per shot.

part UIInteractionPrompt = Action Prompt
in: Screen & Menus (UI)
about: Shows "Press E to open" when the player is close to something.
example: Use it next to a door the player can open.
also: UI Interaction Prompt | UIInteractionPrompt
basic: key action range
field key: Key | The key shown in the prompt.
field action: Words | What pressing the key does, like Open.
field range: Shows Within | How close the player must be, in metres.

part UIObjectiveTracker = Goal List
in: Screen & Menus (UI)
about: Shows the player's current goals and ticks them off.
example: Use it to show "Find the key" in the corner.
also: UI Objective Tracker | UIObjectiveTracker
basic: title maxQuests showDescription
field title: Title | The words above the list.
field maxQuests: Goals Shown | The most goals shown at once.
field showDescription: Show Details | Shows a line about each goal.

part UICompass = Compass Bar
in: Screen & Menus (UI)
about: A strip at the top of the screen that shows which way you face and where places are.
example: Use it to point the way to the next goal.
also: UI Compass | UICompass
basic: showDegrees showMarkerDistance
field showDegrees: Show Degrees | Shows the exact direction as a number.
field showMarkerDistance: Show Distance | Shows how far away each marked place is.

part UIItemTooltipCard = Item Card
in: Screen & Menus (UI)
about: A card with an item's picture, name and details.
example: Use it when the player points at a sword in the bag.
also: UI Item Tooltip Card | UIItemTooltipCard
basic: item showIcon
field item: Item | The item to describe.
field showIcon: Show Picture | Shows the item's picture.

part UIAbilityIcon = Ability Button
in: Screen & Menus (UI)
about: An icon with a key and a cooldown ring for a special move.
example: Use it for a fireball spell that recharges.
also: UI Ability Icon | UI Ability Icon (on a Radial Progress) | UIAbilityIcon
basic: iconPath keyText cooldown
field iconPath: Picture | The icon picture.
field keyText: Key Shown | The key written on the icon.
field cooldown: Recharge Time | Seconds before it can be used again.

part UIDamageNumbers = Pop-Up Numbers
in: Screen & Menus (UI)
about: Numbers that float up when something is hit or healed.
example: Use it to show "-25" over an enemy you hit.
also: UI Damage Numbers | UI Damage Numbers (floating text) | UIDamageNumbers | Damage Numbers
basic: lifetime riseSpeed textSize
field lifetime: Stays For | How many seconds each number stays.
field riseSpeed: Float Speed | How fast the numbers float up.
field textSize: Size | How big the numbers are.

part UIDialogueBox = Talk Box
in: Screen & Menus (UI)
about: A box where conversation text types itself out, with answers to pick.
example: Use it for what a villager says to the player.
also: UI Dialogue Box | UI Dialogue Box (typing text + choices) | UIDialogueBox
basic: charsPerSecond advanceOnClick
field charsPerSecond: Typing Speed | How many letters appear each second.
field advanceOnClick: Click to Continue | A click shows the next line.

part UISlotGrid = Bag Slots
in: Screen & Menus (UI)
about: A grid of slots that shows items.
example: Use it for the player's backpack screen.
also: UI Slot Grid | UISlotGrid

part UIInventoryBind = Bag Slots Link
in: Screen & Menus (UI)
about: Makes Bag Slots show what is in an Inventory.
example: Use it so the backpack screen shows the items the player carries.
also: UI Inventory Bind | UI Inventory Bind (slot grid shows the Inventory) | UIInventoryBind
basic: inventoryName fitRows
field inventoryName: Inventory | The name of the inventory to show.
field fitRows: Fit Rows | Adds rows so every item fits.

part Minimap = Mini Map
in: Screen & Menus (UI)
about: A small map in the corner of the screen.
example: Use it to show the level from above in a corner.
also: Minimap | Mini-map

part MinimapBlip = Map Marker
in: Screen & Menus (UI)
about: Shows this object as a dot or icon on the Mini Map.
example: Use it to show enemies as red dots.
also: Minimap Blip | MinimapBlip

part WorldUI = Floating Label
in: Screen & Menus (UI)
about: Words or a bar that float over an object in the world.
example: Use it to show a name and health bar over an enemy.
also: World UI | World UI (3D label) | WorldUI
part UITooltip = Hover Hint
in: Screen & Menus (UI)
about: Shows a small text box near the pointer while it rests on this button, panel or slider.
example: Use it to explain what a button does when the player points at it.
also: UI Tooltip | UITooltip | Tooltip

part WorldSpaceUI = UI in the World
in: Screen & Menus (UI)
about: Places this object's UI piece in the 3D world at the object's position, facing the camera, without a Canvas.
example: Use it to hang a health bar over a door or a sign over a shop.
also: World Space UI | World Space UI (3D) | WorldSpaceUI

part SettingsScreen = Settings Screen Link
in: Screen & Menus (UI)
about: Connects the ready-made Settings screen to the sound volume, window, picture quality and accessibility options.
example: Use it so the Settings menu's sliders and boxes really change the game.
also: Settings Screen | SettingsScreen

part CaptionOverlay = Captions on Screen
in: Screen & Menus (UI)
about: Draws subtitles and sound captions on screen; the caption settings decide the words, colours and timing.
example: The engine adds it while the game runs; you do not add it by hand.
also: Caption Overlay | CaptionOverlay
)UI3",

// ---- Game Rules (No-Code) --------------------------------------------------------------------------------------------
R"RULES(
part TriggerZone = Detection Zone
in: Game Rules (No-Code)
about: Put it on a collider set to Detect Only. When something enters, it does one action.
example: Use it to win the level when the player reaches the flag.
also: Trigger Zone | Trigger Zone (event) | TriggerZone | Trigger Collider | Trigger
basic: action triggerTag targetName once
field action: Then Do | Set or add to a value, switch the target on or off, win, lose, or quit the game. Win and Lose pause the game.
field triggerTag: Only For Tag | Only objects with this tag set it off. Empty means anything.
field targetName: Target | The object the action works on, by name.
field once: Only Once | Works the first time only.

part Collectible = Pickup
in: Game Rules (No-Code)
about: Something the player touches to collect, for points or health.
example: Use it for coins that add 10 points.
also: Collectible | Collectible (pickup -> score) | Coin
basic: points heal respawn collectorTag
field points: Points | Score added when collected.
field heal: Heals | Health given when collected.
field respawn: Comes Back | Appears again after a while.
field collectorTag: Collected By Tag | Only objects with this tag can collect it.

part DamageOnTouch = Hurts on Touch
in: Game Rules (No-Code)
about: Hurts whatever touches it.
example: Use it for spikes, lava or a moving saw.
also: Damage On Touch | Damage On Touch (hazard) | DamageOnTouch | Hazard
basic: damage interval targetTag knockback
field damage: Damage | How much health it takes on each touch.
field interval: Every (seconds) | How often it hurts while touching.
field targetTag: Only Hurts Tag | Only objects with this tag are hurt. Empty means anything.
field knockback: Push Back | How hard it pushes away what it hurts.

part Teleporter = Teleporter
in: Game Rules (No-Code)
about: Sends whatever enters it to another place.
example: Use it for a magic door to the other side of the map.
also: Teleporter | Portal
basic: destination targetName triggerTag cooldown
field destination: Send To | The place to send things to.
field targetName: Send to Object | Or the name of an object to send things to.
field triggerTag: Only For Tag | Only objects with this tag are sent. Empty means anything.
field cooldown: Wait Between | Seconds before it works again.

part JumpPad = Jump Pad
in: Game Rules (No-Code)
about: Launches whatever touches it up into the air.
example: Use it for a mushroom that bounces the player onto a ledge.
also: Jump Pad | Jump Pad (launch on touch) | JumpPad | Bounce Pad
basic: force forwardBoost triggerTag
field force: Launch Strength | How high it throws things.
field forwardBoost: Forward Push | Also pushes things forward.
field triggerTag: Only For Tag | Only objects with this tag are launched. Empty means anything.

part CheckpointTrigger = Checkpoint
in: Game Rules (No-Code)
about: Saves a checkpoint when the player reaches it, so they can start again from here.
example: Use it halfway through a hard level.
also: Checkpoint Trigger | CheckpointTrigger | Save Point
basic: checkpoint targetTag radius once
field checkpoint: Checkpoint Name | The name of this checkpoint.
field targetTag: Only For Tag | Only objects with this tag set it. Empty means the player.
field radius: Reach | How close the player must come, in metres.
field once: Only Once | Works the first time only.

part Spawner = Spawner
in: Game Rules (No-Code)
about: Makes copies of an object over time, like waves of enemies.
example: Use it to send a new zombie every five seconds.
also: Spawner | Spawn Point
basic: prefabPath interval maxAlive spawnRadius waves
field prefabPath: Saved Object | The saved object to copy.
field interval: Every (seconds) | Seconds between each new copy.
field maxAlive: Most at Once | The most copies there may be at one time.
field spawnRadius: Spread | How far from this spot copies appear, in metres.
field waves: Waves | How many waves of copies to send. 0 means no waves.

part Lifetime = Disappear After
in: Game Rules (No-Code)
about: Removes the object after a number of seconds of play. Pooled objects go back to their pool.
example: Use it so a bullet hole disappears after ten seconds.
also: Lifetime
basic: seconds
field seconds: Seconds | How long before it is removed.

part TimedDestroy = Remove After Time
in: Tools & Advanced
about: Removes broken pieces after a time. Added during play only and never saved.
example: The engine adds it to debris; you do not normally add it yourself.
also: Timed Destroy | TimedDestroy
basic: life
field life: Seconds | How long before it is removed.

part Draggable = Drag in World
in: Game Rules (No-Code)
about: Lets the player drag this object with the mouse or a finger.
example: Use it for puzzle pieces you drag into place.
also: Draggable | Draggable (item)
basic: returnToStart snapToZone axis
field returnToStart: Go Back if Dropped Outside | Returns to where it was when not dropped in a drop place.
field snapToZone: Snap Into Place | Jumps neatly into the drop place.
field axis: Drag Direction | Free, sideways only, or up and down only.

part DropZone = Drop Place
in: Game Rules (No-Code)
about: A place in the world where dragged objects can be dropped.
example: Use it for the slot a puzzle piece fits into.
also: Drop Zone | Drop Zone (item) | DropZone
basic: acceptTag
field acceptTag: Takes Tag | Only takes objects with this tag. Empty takes anything.

part LogicSource = Switch
in: Game Rules (No-Code)
about: A button, floor plate, area or timer that sends an on or off signal.
example: Use it for a floor plate that opens a door when stood on.
also: Logic Source | Logic Source (button / plate / zone / timer) | LogicSource

part LogicTarget = Switch Receiver
in: Game Rules (No-Code)
about: Does something when a Switch sends a signal: open a door, light a lamp.
example: Use it on a door that opens when the lever is pulled.
also: Logic Target | Logic Target (door / light / spawner / event) | LogicTarget

part Projectile3D = Projectile
in: Game Rules (No-Code)
about: Flies forward and hurts what it hits: a bullet, an arrow or a fireball.
example: Use it on an arrow the player shoots.
also: Projectile 3D | Projectile3D | Bullet
basic: velocity damage lifetime gravityScale
field velocity: Speed and Direction | Which way and how fast it flies.
field damage: Damage | How much health it takes from what it hits.
field lifetime: Life (seconds) | How long before it disappears.
field gravityScale: Gravity Strength | 0 flies straight, 1 drops like a thrown ball.

part MeleeAttacker = Close Attack
in: Game Rules (No-Code)
about: Swings at things close by: a sword, a punch or a bite.
example: Use it so the player swings a sword with the left mouse button.
also: Melee Attacker | MeleeAttacker | Melee
basic: damage range cooldown attackKey
field damage: Damage | How much health each hit takes.
field range: Reach | How far the swing reaches, in metres.
field cooldown: Wait Between | Seconds before it can swing again.
field attackKey: Attack Key | The key that swings.

part RangedWeapon = Gun
in: Game Rules (No-Code)
about: Shoots from a distance, with ammo and reloading.
example: Use it for a pistol that fires with the left mouse button.
also: Ranged Weapon | Ranged Weapon (gun) | RangedWeapon
basic: damage fireRate range magazine reloadTime
field damage: Damage | How much health each shot takes.
field fireRate: Shots per Second | How many shots a second while firing.
field range: Reach | How far the shots go, in metres.
field magazine: Shots Before Reload | How many shots before it must reload.
field reloadTime: Reload Time | How many seconds reloading takes.

part DialogueRunner = Conversation
in: Game Rules (No-Code)
about: Starts a conversation when the player is close and presses a key.
example: Use it so a villager talks when you press E.
also: Dialogue Runner | Dialogue Runner (talk with E) | DialogueRunner | Dialogue

part StoryState = Story Notes
in: Game Rules (No-Code)
about: Remembers what has happened in the story, like "met the king".
example: Use it so the guard says something new after the king is met.
also: Story State | Story State (story variables) | StoryState

part TurnManager = Turn Taker
in: Game Rules (No-Code)
about: Lets players and characters take turns, one after another.
example: Use it for a board game or a turn-based battle.
also: Turn Manager | TurnManager

part Saveable = Keep When Saving
in: Game Rules (No-Code)
about: Marks an object so its place and values are kept in a saved game.
example: Use it on a chest so it stays open after loading.
also: Saveable | Saveable (keep when saving)

part SaveConfig = Save Settings
in: Game Rules (No-Code)
about: How the game saves itself: how often and how many save slots.
example: Use it so the game saves every five minutes.
also: Save Settings | Save Settings (autosave) | SaveConfig
basic: autosaveInterval autosaveOnSceneStart autosaveSlots
field autosaveInterval: Save Every | Seconds of play between automatic saves. 0 turns it off.
field autosaveOnSceneStart: Save at Level Start | Saves each time a new scene starts.
field autosaveSlots: Save Slots | How many automatic saves are kept.

part AutoSave = Auto Save
in: Game Rules (No-Code)
about: Saves the game by itself every few minutes.
example: Use it so players never lose much progress.
also: Auto Save | AutoSave
part ActionList = Action List
in: Game Rules (No-Code)
about: The older no-code script: a trigger starts it, conditions check, then steps run one after another.
example: Use it in old scenes; for new work use a Visual Script.
also: Actions | ActionList | Action List (older visual script)

part BuilderMode = Builder Mode
in: Game Rules (No-Code)
about: Lets the player build while walking around: place shapes or saved objects, remove them, save the result.
example: Use it to build a level from inside the game, then save it as an object template.
also: Builder Mode | Builder Mode (in-game) | BuilderMode

part BuildPiece = Built Piece
in: Game Rules (No-Code)
about: Remembers a built wall or floor's material (wood, stone or metal), health and cost, for repairs and refunds.
example: The engine adds it to every piece the Base Builder places.
also: Build Piece | BuildPiece
)RULES",

// ---- Items, Stats & Quests -------------------------------------------------------------------------------------------
R"ITEMS(
part Inventory = Inventory
in: Items, Stats & Quests
about: A bag of items the player or a character carries.
example: Use it so the player can carry keys, potions and coins.
also: Inventory | Bag

part ItemPickup = Item on the Ground
in: Items, Stats & Quests
about: An item lying in the world that goes into the Inventory when picked up.
example: Use it for a potion the player picks up.
also: Item Pickup | ItemPickup

part LootSource = Loot Drop
in: Items, Stats & Quests
about: Drops random items, like an enemy when defeated.
example: Use it so a defeated wolf drops fur or meat.
also: Loot Source | LootSource | Loot Table

part ChestInventory = Chest
in: Items, Stats & Quests
about: A box or chest that holds items the player can take.
example: Use it for a treasure chest with gold inside.
also: Chest / Container | ChestInventory | Container

part Equipment = Worn Items
in: Items, Stats & Quests
about: What a character wears and holds: helmet, armour, sword.
example: Use it so wearing a helmet adds armour.
also: Equipment | Gear

part Stats = Character Numbers
in: Items, Stats & Quests
about: A character's numbers, like strength, speed and level.
example: Use it so leveling up makes the hero stronger.
also: Stats | Attributes

part Crafting = Crafting
in: Items, Stats & Quests
about: Turns items into new items with recipes.
example: Use it so wood and stone make an axe.
also: Crafting

part CraftingMenu = Crafting Screen
in: Items, Stats & Quests
about: A ready-made screen that lists recipes and lets the player craft.
example: Use it to open a crafting list with C.
also: Crafting Menu | Crafting Menu (auto UI) | CraftingMenu

part CraftingStation = Workbench
in: Items, Stats & Quests
about: A place where some recipes can only be made, like an anvil.
example: Use it so swords can only be made at the forge.
also: Crafting Station | CraftingStation

part Consumables = Usable Items
in: Items, Stats & Quests
about: Says what eating, drinking or using an item does to the player's numbers.
example: Use it so an apple fills hunger by 20.
also: Consumables | Consumables (items -> stats)

part QuestLog = Quest List
in: Items, Stats & Quests
about: Keeps every quest of the game and where the player is in each. One per scene.
example: Use it for "Find the lost cat" and its steps.
also: Quest Log | Quest Log (one per scene) | QuestLog | Quests

part QuestTrigger = Quest Step Area
in: Items, Stats & Quests
about: Moves a quest on when the player reaches this place.
example: Use it so reaching the cave ticks off "Find the cave".
also: Quest Trigger | Quest Trigger (reach zone) | QuestTrigger

part SurvivalStats = Survival Needs
in: Items, Stats & Quests
about: Health, hunger, thirst and other needs that change over time.
example: Use it so the player must eat and drink to stay alive.
also: Survival Stats | Survival Stats (native) | SurvivalStats

part SurvivalSave = Survival Save
in: Items, Stats & Quests
about: Saves and loads the player's needs, bag and position in a survival game.
example: Use it so hunger and items are kept after quitting.
also: Survival Save / Load | SurvivalSave

part SurvivalZone = Survival Area
in: Items, Stats & Quests
about: An area that changes the player's needs while they are inside, like a cold cave.
example: Use it so a campfire warms the player up.
also: Survival Zone | Survival Zone (trigger) | SurvivalZone

part HealthStat = Health
in: Items, Stats & Quests
about: How much health the character has; at 0 they are defeated.
example: Use it so the player can be hurt and healed.
also: Stat: Health | HealthStat

part HungerStat = Hunger
in: Items, Stats & Quests
about: Goes down over time; eating fills it up.
example: Use it so the player must find food.
also: Stat: Hunger | HungerStat

part ThirstStat = Thirst
in: Items, Stats & Quests
about: Goes down over time; drinking fills it up.
example: Use it so the player must find water in the desert.
also: Stat: Thirst | ThirstStat

part StaminaStat = Stamina
in: Items, Stats & Quests
about: Used up by running and jumping; comes back while resting.
example: Use it so the player cannot sprint forever.
also: Stat: Stamina | StaminaStat

part OxygenStat = Air
in: Items, Stats & Quests
about: Runs out under water; comes back in the open air.
example: Use it so the player must come up to breathe.
also: Stat: Oxygen | OxygenStat | Oxygen

part TemperatureStat = Body Warmth
in: Items, Stats & Quests
about: Goes up in the heat and down in the cold.
example: Use it so the player needs a coat in the snow.
also: Stat: Temperature | TemperatureStat | Temperature

part SleepStat = Tiredness
in: Items, Stats & Quests
about: Goes down while awake; sleeping fills it up.
example: Use it so the player must sleep each night.
also: Stat: Sleep / Energy | SleepStat | Energy

part SanityStat = Calm
in: Items, Stats & Quests
about: Goes down in scary places; comes back in safe ones.
example: Use it so dark caves make the player's view shake.
also: Stat: Sanity | SanityStat | Sanity

part RadiationStat = Radiation
in: Items, Stats & Quests
about: Goes up in poisoned areas and hurts when it gets high.
example: Use it for a glowing area the player should avoid.
also: Stat: Radiation | RadiationStat

part PoisonStat = Poison
in: Items, Stats & Quests
about: Hurts the player a little at a time until it wears off or is cured.
example: Use it for a snake bite that hurts for a while.
also: Stat: Poison | PoisonStat

part BleedingStat = Bleeding
in: Items, Stats & Quests
about: Hurts the player a little at a time until it is bandaged.
example: Use it so deep cuts need a bandage.
also: Stat: Bleeding | BleedingStat

part WetnessStat = Wetness
in: Items, Stats & Quests
about: Goes up in rain and water, and makes the cold worse.
example: Use it so the player dries off by a fire.
also: Stat: Wetness | WetnessStat

part CarryWeightStat = Carry Weight
in: Items, Stats & Quests
about: How much the player carries; too much slows them down.
example: Use it so a full backpack makes the player walk slowly.
also: Stat: Carry Weight | CarryWeightStat

part StatusEffectStat = Status Effects
in: Items, Stats & Quests
about: Effects that last a while, like being fast, slow or on fire.
example: Use it for a speed potion that lasts 30 seconds.
also: Status Effects | StatusEffectStat
part InventoryUI = Hotbar and Backpack Screen
in: Items, Stats & Quests
about: Draws an Inventory as a hotbar along the bottom and a backpack grid opened with a key.
example: Use it next to an Inventory so the player can pick items with keys 1 to 9.
also: Inventory UI | Inventory UI (hotbar + backpack) | InventoryUI

part GridInventory = Grid Bag
in: Items, Stats & Quests
about: A bag where each item takes up a block of squares, so a rifle needs more room than a can.
example: Use it for a backpack, vest or crate where space matters.
also: Grid Inventory | GridInventory

part GridInventoryUI = Grid Bag Screen
in: Items, Stats & Quests
about: Draws Grid Bags on screen and lets the player drag items between them.
example: Use it next to a Grid Bag so the player can sort their backpack.
also: Grid Inventory UI | GridInventoryUI
)ITEMS",

// ---- Online Play, Scripts, Tools & Advanced --------------------------------------------------------------------------
R"ONLINE(
part NetworkManager = Online Game Host
in: Online Play
about: Hosts or joins an online game and keeps players connected.
example: Use it once per scene so friends can join your game.
also: Network Manager | NetworkManager

part NetworkSync = Online Copy
in: Online Play
about: Keeps this object's position and animation the same for every player online.
example: Use it on each player so others see them move.
also: Network Sync | Network Sync (replicate transform) | NetworkSync
basic: authority syncAnimation
field authority: Who Controls It | The host, or the player who owns it.
field syncAnimation: Share Animation | Other players also see its animations.

part NetworkObject = Online Object
in: Online Play
about: Gives this object one id that every player in the online game shares.
example: Use it on a door so every player sees it open.
also: Network Object | NetworkObject
basic: authority
field authority: Who Controls It | The host, or the player who owns it.

part NetworkTransform = Online Position
in: Online Play
about: Shares this object's position, turn and size with every player.
example: Use it on a ball that every player can kick.
also: Network Transform | NetworkTransform

part NetworkPlayerSpawner = Online Player Maker
in: Online Play
about: Makes a player object for each person who joins.
example: Use it so every friend who joins gets their own hero.
also: Network Player Spawner | NetworkPlayerSpawner
basic: prefabFile spawnPoint spawnSpread
field prefabFile: Player Object | The saved object each joining player gets.
field spawnPoint: Start Point | Where new players appear.
field spawnSpread: Spread | How far apart new players appear, in metres.

part NetworkAvatarMotion = Online Movement Look
in: Online Play
about: Plays walk and run animations on other players as they move.
example: Use it so friends' heroes walk instead of sliding.
also: Network Avatar Motion | NetworkAvatarMotion
basic: runSpeed turnSpeed
field runSpeed: Run From Speed | Above this speed the run animation plays.
field turnSpeed: Turn Speed | How quickly the body turns to face where it moves.

part SyncVar = Shared Value
in: Online Play
about: A named value that every player in the online game sees the same.
example: Use it for the team score.
also: Sync Var | SyncVar | Network Variable
basic: name value
field name: Name | The name of the shared value.
field value: Value | The value it starts with.

part NetInventory = Online Inventory
in: Online Play
about: An inventory the host looks after, so players cannot cheat items in.
example: Use it for a shared team chest in an online game.
also: Net Inventory | Net Inventory (host-owned) | NetInventory

part AntiCheatConfig = Cheat Protection
in: Online Play
about: Rules the host uses to catch players who cheat.
example: Use it to catch players who move too fast.
also: Anti-Cheat Config | AntiCheatConfig | Anti-Cheat

part NetValidator = Message Check
in: Online Play
about: Checks each message a player sends before the host accepts it.
example: Use it so a player cannot claim to deal a million damage.
also: Net Validator | Net Validator (RPC rule) | NetValidator

part LocalPlayerInput = Player Controls
in: Characters & Movement
about: Says which keyboard or gamepad a local player uses, and which controls they have.
example: Use it so two players share one screen with two gamepads.
also: Player Input | Player Input (a local player: device, control scheme, action maps) | LocalPlayerInput
basic: device scheme autoSwitch
field device: Device | Any (switches to the last one used), Keyboard, or Controller.
field scheme: Control Set | Which set of controls this player uses.
field autoSwitch: Switch Automatically | Uses whatever device was touched last.

part ScriptComponent = Script
in: Scripts
about: Runs a script you wrote as text on this object.
example: Use it to write your own rules, like opening a door with a key.
also: Script | ScriptComponent | OkayScript

part VisualScriptComponent = Visual Script
in: Scripts
about: Runs blocks you joined together, no typing needed.
example: Use it to make a light turn on when the player comes close.
also: Visual Script | VisualScriptComponent | Node Script
)ONLINE",
};

const char* const* TableChunks(std::size_t& count) {
    count = sizeof(kChunks) / sizeof(kChunks[0]);
    return kChunks;
}

} // namespace detail
} // namespace displaynames
} // namespace okay
