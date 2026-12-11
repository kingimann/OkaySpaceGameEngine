#pragma once
#include "okay/Scene/Component.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Render/Color.hpp"
#include <cstdint>
#include <memory>
#include <string>

namespace okay {

/// Holds a 3D mesh to be drawn at the GameObject's Transform. Rendered solid
/// (flat-shaded, back-face-culled, depth-sorted) by both the editor and the
/// player; enable `wireframe` for an edges-only view.
class MeshRenderer final : public Component {
public:
    Mesh  mesh;
    /// Set by a MeshModifiers stack: the evaluated mesh that is drawn, cast shadows,
    /// collided with and exported. `mesh` stays the editable base every tool works on.
    /// Also set while `mesh` holds per-corner UVs (mesh edit mode keeps it welded):
    /// then it is `mesh` split at the UV seams, so the texture draws exactly.
    /// Null = draw `mesh` itself. Never saved (rebuilt from the stack on load).
    std::shared_ptr<Mesh> modifiedMesh;
    std::uint64_t modifiedHash = 0;   ///< runtime: inputs modifiedMesh was last built from
    /// The mesh to draw / collide with: the modifier result if there is one, else `mesh`.
    const Mesh& DisplayMesh() const { return modifiedMesh ? *modifiedMesh : mesh; }
    /// Set by a deformer (SkinnedMesh) that rewrites `mesh` every frame: auto-fit
    /// colliders then keep their size instead of chasing each pose.
    bool  deformed = false;
    Color color = Color::White;        // base (albedo) color
    /// Runtime only: while a camera rig has made this mesh see-through, the alpha it had before (-1 = not faded).
    /// A scene saved meanwhile stores this one, not the faded value.
    float fadeBaseAlpha = -1.0f;
    /// A picture per material slot (Mesh::triSlot): slot i draws with slotTextures[i] when it is
    /// not empty, else with `texture`. Drawn by the software renderer; the GPU renderers do not
    /// use it yet (they show the slot colours).
    std::vector<std::string> slotTextures;

    /// Which surface/shading model the renderer uses ("Shader" on a
    /// Material). Standard = the full lit PBR-ish model; Unlit = flat base color, no
    /// lighting; Toon = cel-shaded (the diffuse banded into `toonBands` hard steps
    /// with a single hard specular glint).
    /// Standard = full lit; Unlit = flat base; Toon = cel bands; Gradient = a two-colour
    /// ramp by surface up-ness (gradientBottom -> gradientTop); Fresnel = a glowing rim
    /// look (base darkened, edges lit by rimColor). New models are honoured by the
    /// software renderer and the GPU (GL / D3D11) renderers.
    /// Custom = the surface comes from an .okayshader file (`customShader`), our own shader language
    /// (okay/Render/OkayShader.hpp): every renderer lights it like Standard. A file that does not compile
    /// draws magenta and logs the error.
    /// Hair (round 13; after Custom, so saved values keep their meaning): strands along the Brushed Highlights direction
    /// (anisotropyRotation from the texture's u), lit by the Kajiya-Kay model with two shifted highlights.
    enum class Shader { Standard, Unlit, Toon, Gradient, Fresnel, Iridescent, Hologram, Posterize, Velvet, Custom, Hair };
    Shader shader = Shader::Standard;
    /// Custom shader: the .okayshader file, and the material's values for its properties and textures
    /// as text ("speed=0.5;hot=1,0.5,0.1;tex:detail=rock.png", see oshader::ResolveProperties).
    std::string customShader;
    std::string shaderParams;
    /// Number of cel bands for the Toon shader (2-6 reads best). Ignored otherwise.
    int    toonBands = 3;
    /// Gradient shader endpoints (bottom = downward faces, top = upward faces).
    Color  gradientTop    = Color::FromBytes(120, 180, 255);
    Color  gradientBottom = Color::FromBytes(20, 30, 60);

    /// Rim / Fresnel backlight (per-material; works with any shader, great with Toon):
    /// a colored glow that strengthens toward grazing angles (1 - n·view)^power. 0 = off.
    float  rimStrength = 0.0f;
    float  rimPower    = 3.0f;
    Color  rimColor    = Color::White;

    /// Real (shadow-mapped) shadows: does this mesh block light, and does it show
    /// the shadows other meshes cast on it? Turn casting off for skyboxes, decals,
    /// big terrain that never occludes anything; receiving off for emissive props.
    bool   castShadows    = true;
    bool   receiveShadows = true;
    /// Glow light: a glowing (emissive) object also lights its surroundings, like a small lamp of its colour that reaches this
    /// many metres. 0 = off (the object only glows itself).
    float  glowLightRange = 0.0f;

    /// Ground contact shadow: cast a flat "blob" shadow projected onto the horizontal
    /// plane y = groundShadowY along the light, so objects sit on the ground instead of
    /// looking like they float. A cheap FALLBACK: it is drawn only while real shadow
    /// maps are off (Shadows disabled, or the sun doesn't cast shadows).
    /// On by default; turn off for flying/UI/skybox meshes.
    bool   groundShadow         = true;
    float  groundShadowY        = 0.0f;    // world height of the ground plane
    float  groundShadowStrength = 0.5f;    // 0..1 darkness of the shadow

    /// Silhouette outline (inverted-hull): render an expanded shell of back faces in a
    /// solid color behind the mesh, leaving a clean cartoon edge. Pairs with Toon.
    bool   outline      = false;
    Color  outlineColor = Color::Black;
    float  outlineWidth = 0.03f;   // world units the hull is pushed out along normals

    /// Scrolling UV (animated texture): the texture offset advances by this many UV
    /// units per second — flowing water, lava, conveyor belts, scrolling skies.
    Vec2   uvScroll{0.0f, 0.0f};

    /// Triplanar mapping: project the texture along the three world axes and blend by
    /// the surface normal, so terrain, cliffs and arbitrary meshes texture cleanly
    /// with NO UV seams or stretching. Uses `tiling` as world-space scale.
    bool   triplanar = false;
    bool  enabled = true;      // when false the mesh is not drawn (e.g. the local
                               // player's own body in first person)
    bool  wireframe = false;   // solid by default; true = edges only
    /// Render both faces of each triangle (no back-face culling) — for planes,
    /// flags, foliage cards, and the insides of open meshes like Tube.
    bool  doubleSided = false;

    // ---- Material (honored by the software renderer) ------------------
    /// Self-illumination added on top of lighting (glowing screens, lava, neon).
    Color emissive = Color::Black;
    /// Blinn-Phong specular highlight: intensity [0,1] and tightness (exponent).
    float specular  = 0.0f;
    float shininess = 16.0f;
    /// Skip lighting entirely and draw the flat base color.
    bool  unlit = false;
    /// Optional texture image (PNG/JPG…). When set, the solid renderer maps it
    /// onto the mesh (planar/box projection) tinted by `color`. Build Game
    /// bundles the file alongside the exe.
    std::string texture;
    /// Texture repeat across the surface (UVs are multiplied by this).
    Vec2 tiling = {1.0f, 1.0f};
    /// Texture offset (added to UVs after tiling) — slide/position a texture or atlas.
    Vec2 texOffset = {0.0f, 0.0f};

    /// How the texture is sampled. Smooth = bilinear (good for photos/3D); Pixel =
    /// nearest-neighbour (crisp pixel-art, no up-close blur).
    enum class TexFilter { Smooth, Pixel };
    TexFilter texFilter = TexFilter::Smooth;

    /// Optional tangent-space normal map (PNG, RGB = XYZ in 0..1). Adds bumpy
    /// surface detail (per-pixel lighting only) without extra geometry. Build Game
    /// bundles the file alongside the exe.
    std::string normalMap;
    /// Strength of the normal map perturbation (0 = flat, 1 = full).
    float normalStrength = 1.0f;

    /// Environment reflectivity [0,1]: how much the surface mirrors the scene's
    /// sky gradient (per-pixel lighting only). 0 = matte, higher = glossy/metal.
    /// Fresnel-weighted, so edges always reflect a little more than face-on.
    float reflectivity = 0.0f;

    /// Optional specular/gloss map (grayscale PNG): its per-texel luminance scales
    /// the specular highlight and reflection, so one material can mix shiny and
    /// matte regions (per-pixel lighting only). Build Game bundles the file.
    std::string specularMap;

    /// Optional ambient-occlusion map (grayscale PNG, like Occlusion slot
    /// / AO input): its per-texel luminance darkens the ambient + diffuse
    /// in creases and contact areas the direct lighting can't see, grounding the
    /// surface. 1 (white) = fully lit, 0 (black) = fully occluded. Build Game
    /// bundles the file. `aoStrength` blends it in (0 = off, 1 = full).
    std::string aoMap;
    float aoStrength = 1.0f;

    /// glTF packed metallic-roughness: the green channel is roughness, the blue
    /// channel is metallic. Multiplied with `metallic` and the roughness implied
    /// by `shininess`. Empty = the scalar fields alone (every older material).
    std::string metallicRoughnessMap;
    /// glTF emissive texture, multiplied with `emissive`. Empty = the colour alone.
    std::string emissiveMap;

    /// Metalness [0,1]: metals lose their diffuse and tint both their specular
    /// highlight and their environment reflection by the albedo color (so gold
    /// reflects gold). 0 = dielectric (plastic/wood), 1 = pure metal.
    float metallic = 0.0f;
    /// Roughness [0,1] for the physically based renderer (OkayRenderer): 0 a mirror, 1 fully rough. -1 (every older
    /// material) means "from `shininess`" (Blinn-Phong exponent n -> roughness (2 / (n + 2))^(1/4)). Model import sets it
    /// from glTF's roughness so it reads back exactly; with a metal-roughness map it is the factor the map multiplies.
    float roughness = -1.0f;

    // ---- Richer material models (OkayRenderer, lit.okayshader; docs/rendering/okay_renderer.md "Material models") ----
    // All 0 / black by default: a material looks as before until one is set. Model import fills them from glTF's
    // KHR_materials_clearcoat / _sheen / _anisotropy / _emissive_strength / _diffuse_transmission / _volume.
    /// Clear coat: a second, clear glossy layer on top (car paint, lacquer, varnish). 0 none .. 1 full.
    float clearCoat = 0.0f;
    /// The clear coat's own roughness (0 a mirror-like coat .. 1).
    float clearCoatRoughness = 0.03f;
    /// Sheen: the soft bright rim of cloth and velvet (its colour; black = none).
    Color sheenColor = Color{0.0f, 0.0f, 0.0f, 1.0f};
    /// How widely the sheen spreads (0 a tight rim .. 1 broad).
    float sheenRoughness = 0.5f;
    /// Subsurface: light that soaks into the surface and comes out further on (skin, wax, leaves). 0 none .. 1.
    float subsurface = 0.0f;
    /// The colour the light takes inside (skin: red).
    Color subsurfaceColor = Color{1.0f, 0.35f, 0.25f, 1.0f};
    /// How far light spreads under the surface before it comes out again, in metres (round 13; skin about 1 cm): OkayRenderer
    /// blurs the light of a Subsurface material across its surface by this times Subsurface, per colour by the Subsurface
    /// Colour (red light spreads furthest in skin). 0: no blur.
    float subsurfaceRadius = 0.01f;
    /// How thick the object is where light passes through it, in metres (thin parts glow when lit from behind).
    float thickness = 0.1f;
    /// Anisotropy: highlights stretched along one direction (brushed metal, hair, satin). -1 .. 1 (0 none).
    float anisotropy = 0.0f;
    /// The stretch's direction, in degrees from the mesh's tangent (its texture's u direction).
    float anisotropyRotation = 0.0f;
    /// Multiplies the emissive colour (glTF's emissive strength): values above 1 glow past white and bloom.
    float emissiveStrength = 1.0f;
    /// The glow's brightness in real-world units, nits (candela per square metre: a phone screen about 500, a lamp's
    /// shade a few thousand), on the same scale as lights in lux and lumens. 0 = off (the colour and strength alone);
    /// above 0 it multiplies the emissive colour by pi * nits / the scene's reference lux (Lighting.hpp SimpleEmissionFromNits).
    float emissiveNits = 0.0f;
    /// Transmission: how much light passes through the surface instead of being diffused (glass, water, thin plastic):
    /// 0 opaque .. 1 clear. OkayRenderer refracts the scene behind (by `ior` over `thickness`) and blurs it by roughness.
    float transmission = 0.0f;
    /// Index of refraction (how strongly the surface bends the light through it: glass 1.5, water 1.33, diamond 2.4).
    float ior = 1.5f;
    /// The colour white light takes after `attenuationDistance` inside (tinted glass); with `thickness`, thick parts
    /// absorb more (Beer-Lambert).
    Color attenuationColor = Color{1.0f, 1.0f, 1.0f, 1.0f};
    /// Metres of material after which light has the attenuation colour (0: no absorption).
    float attenuationDistance = 0.0f;
    /// Material maps for the models above (glTF's): clear coat strength (red), clear coat roughness (green), sheen colour
    /// (rgb), sheen roughness (alpha), brushed direction (red-green, -1..1) and strength (blue). OkayRenderer reads them as
    /// 128 x 128 copies (their pictures share the lit program's data picture). Empty = none.
    std::string clearCoatMap, clearCoatRoughnessMap, sheenColorMap, sheenRoughnessMap, anisotropyMap;

    // ---- Depth in a flat surface (OkayRenderer: parallax occlusion mapping; docs/rendering/okay_renderer.md "Round 11") ----
    /// A height picture (its red channel: white the top of the surface, black the deepest part). With one, the surface
    /// shows real depth as the camera moves, the high parts hiding the low ones, though the mesh stays flat. OkayRenderer
    /// reads it as a 128 x 128 copy (it shares the lit program's data picture, as the maps above). Empty = flat.
    std::string heightMap;
    /// How deep black lies under the surface, as a share of one repeat of the texture (0.05: a twentieth of its width).
    float heightScale = 0.05f;
    /// The high parts shade the low parts from the sun (a second march, toward the sun).
    bool heightShadows = true;
    /// Cut the surface off where the view ray leaves the texture's 0..1 square before it lands: a real silhouette at the
    /// edge of a mesh whose texture covers it exactly once (a plane, a wall panel). Leave off where the texture wraps
    /// around the mesh (a ball, a pipe): the seam would open.
    bool heightClipEdges = false;

    // ---- Cut-out (alpha-tested) surfaces (OkayRenderer; docs/rendering/okay_renderer.md "Round 12") ----
    /// Leaves, fences, grass cards: where the colour picture's opacity times `color`'s alpha is under this level the
    /// surface is cut away (not drawn, casts no shadow, hides nothing); everywhere else it is solid, whatever its alpha.
    /// 0 = off (the alpha blends, as before). glTF's alphaMode MASK sets it from alphaCutoff (0.5 when not given).
    float alphaCutoff = 0.0f;
    /// A cut-out material (alphaCutoff above 0): solid where it is not cut, so it is drawn with the opaque meshes.
    bool CutOut() const { return alphaCutoff > 0.0f; }
    /// Drawn blended over what is behind it: alpha under 1 and not a cut-out material.
    bool Blended() const { return color.a < 0.999f && !CutOut(); }

    /// Optional matcap (lit-sphere) image, sampled by the camera-space normal.
    /// This is the technique MakeHuman uses for soft, skin-like shading: it bakes
    /// the entire lighting response into a sphere image, so subtle surface relief
    /// (eye sockets, nose, lips on a face mesh) reads clearly even in a flat
    /// software renderer. The sampled value multiplies the (per-face) base color.
    /// Set to a registered in-memory image name (see RegisterTexture). Empty = off.
    std::string matcap;

    /// Optional .OBJ model file. When set, the scene loader replaces `mesh` with
    /// the loaded geometry (and Build Game bundles the file alongside the exe).
    std::string meshPath;
    /// Fingerprint (modeling::GeometryHash) of the geometry `meshPath` held when
    /// it was loaded, so saving can tell an edited mesh from the file's (0 = not
    /// known yet). Not saved.
    std::uint64_t meshPathHash = 0;

    /// Procedural variant for named nature props (Tree/Pine/Rock/Bush). 0 = the
    /// canonical model; nonzero regenerates a deterministically-varied shape via
    /// Mesh::FromNameSeeded, so a scattered forest isn't identical clones. Stored
    /// per object (one int) so variation survives save/load without baking geometry.
    int meshVariant = 0;

    MeshRenderer() : mesh(Mesh::Cube()) {}
    explicit MeshRenderer(Mesh m) : mesh(std::move(m)) {}
};

} // namespace okay
