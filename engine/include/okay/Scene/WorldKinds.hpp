#pragma once
// World Building: the ready-made shapes a scene can be built from, as plain data (no scene, no window). One table for
// the Scene view's add menu and the Hierarchy create menu (editor/SceneAddMenu.hpp aliases these), for object.create /
// world.place and for the registry (okay/Automation/Registry.hpp), so a shape added here shows up in all of them.
// `mesh` is the name Mesh::FromName takes. Moved here from editor/SceneAddMenu.hpp (2026-12-09); our own data.

namespace okay::world {

/// `label` is what a menu shows, `mesh` the name Mesh::FromName takes.
struct ShapeEntry { const char* label; const char* mesh; };

inline constexpr ShapeEntry kPrimitives[] = {
    {"Cube", "Cube"}, {"Sphere", "Sphere"}, {"Cylinder", "Cylinder"}, {"Capsule", "Capsule"}, {"Cone", "Cone"}, {"Plane", "Plane"},
    {"Pyramid", "Pyramid"}, {"Wedge", "Wedge"}, {"Torus", "Torus"}, {"Torus Knot", "TorusKnot"}, {"Icosphere", "Icosphere"},
    {"Hemisphere", "Hemisphere"}, {"Stairs", "Stairs"}, {"Gear", "Gear"}, {"Prism", "Prism"}, {"Octahedron", "Octahedron"},
    {"Disc", "Disc"}, {"Tetrahedron", "Tetrahedron"}, {"Bipyramid", "Bipyramid"}, {"Rounded Box", "RoundedBox"}, {"Quad", "Quad"},
};
inline constexpr ShapeEntry kNature[] = {
    {"Tree", "Tree"}, {"Pine", "Pine"}, {"PalmTree", "PalmTree"}, {"DeadTree", "DeadTree"}, {"Bush", "Bush"}, {"Rock", "Rock"},
    {"Mushroom", "Mushroom"}, {"Cactus", "Cactus"}, {"Crystal", "Crystal"},
};
inline constexpr ShapeEntry kProps[] = {
    {"Barrel", "Barrel"}, {"Crate", "Crate"}, {"Fence", "Fence"}, {"Well", "Well"}, {"StreetLamp", "StreetLamp"},
    {"Campfire", "Campfire"}, {"Lantern", "Lantern"}, {"Chest", "Chest"}, {"Signpost", "Signpost"}, {"Cart", "Cart"},
    {"Tent", "Tent"}, {"Bench", "Bench"},
};
inline constexpr ShapeEntry kStructures[] = {
    {"House", "House"}, {"Tower", "Tower"}, {"Windmill", "Windmill"}, {"Bridge", "Bridge"}, {"RockArch", "RockArch"},
};

} // namespace okay::world
