#pragma once
// Layered materials: how a model looks, made from a base and layers on top, each layer laid where its masks say
// (edges that stick out, hollows, faces turned up, low places, some parts, noise), and baked into the model's own
// pictures (colour, metal-roughness, normal, ambient occlusion) in its picture wrap. Software only, the same every time.
//
//   BakeLayeredMaterial  the pictures for one model (and, optionally, a detailed model to take the surface from)
//   MaterialPresets      named starting points (painted metal, worn wood, stone, leather, cloth, plastic, rubber,
//                        glass-like): plain data, a base and layers each
//
// How it works, written from the general method (not from any program's code):
//   - The masks come from a bake of the model itself (Bake.hpp BakeTextures with BakeTexels): curvature (sticking out
//     or hollow), ambient occlusion (closed in), the place (height), the facing, the thickness and the part of every
//     texel. A mask term is a ramp: 0 below `from`, 1 above `to`, smooth between (to < from turns it round).
//   - Noise is laid in space, at the texel's place on the model (ProcTexture.hpp proctex_detail::Noise3: gradient
//     noise from Perlin 1985/2002, cellular noise from Worley 1996), so it runs on across the cuts of the wrap.
//   - Layers are blended in order over the base: colour, roughness and metal mix by the layer's mask times its
//     strength; its bump raises a height that becomes the normal map's slope (added to the detailed model's normal map
//     when there is one).
// Our own code and names.
#include "okay/Graphics/Image.hpp"
#include "okay/Modeling/Bake.hpp"
#include "okay/Render/Mesh.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::modeling {

/// A ramp from `from` (0) to `to` (1); `on` false = the term is not used.
struct MaskRamp {
    bool  on = false;
    float from = 0.0f, to = 1.0f;
    float At(float x) const;
};

/// Noise laid on the model: gradient (smooth blotches) or cellular (cells, cracks), `scale` cycles across the model's
/// size, read through a ramp.
struct MaskNoise {
    bool  on = false;
    bool  cellular = false;
    float scale = 4.0f;
    int   octaves = 4;
    MaskRamp ramp{true, 0.4f, 0.6f};
};

struct LayerMask {
    MaskRamp convex;     ///< how much the surface sticks out there (curvature 0..1)
    MaskRamp cavity;     ///< how closed in or hollow it is (the larger of 1 - ao and -curvature, 0..1)
    MaskRamp height;     ///< the place from the model's bottom (0) to its top (1)
    MaskRamp facing;     ///< how much the surface faces `facingDir` (-1 away .. 1 towards)
    Vec3     facingDir{0, 1, 0};
    MaskRamp thin;       ///< how thin the model is there (1 - thickness, 0..1)
    std::vector<std::string> parts;   ///< only on these parts (by name, or a name start such as "leg" for leg/2)
    MaskNoise noise;
    bool invert = false;
};

struct MaterialLayer {
    std::string name;
    Color colour{0.5f, 0.5f, 0.5f, 1.0f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    float strength = 1.0f;       ///< the most the layer covers (0..1)
    float bump = 0.0f;           ///< how far the layer raises the surface where it lies (-1..1)
    LayerMask mask;
};

struct LayeredMaterial {
    std::string name;
    Color base{0.7f, 0.7f, 0.7f, 1.0f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    std::string texture;         ///< a built-in proc: texture multiplied with the base colour ("" none)
    float tile = 1.0f;           ///< how often the texture repeats across the picture wrap
    float variation = 0.0f;      ///< how much the base colour wanders (gradient noise, 0..1)
    float variationScale = 3.0f;
    float partVariation = 0.0f;  ///< how much each part's colour differs a little from the others (0..1)
    float grain = 0.0f;          ///< fine bump over the base (gradient noise, 0..1)
    float grainScale = 40.0f;
    bool  cellGrain = false;     ///< grain from cellular noise (pebbled leather, stone) instead of gradient noise
    float clear = 0.0f;          ///< how see-through (0 opaque .. 1 clear; for glass-like)
    bool  faceColours = false;   ///< the base colour is the low model's own face colours (its paint), not `base`
    std::uint32_t seed = 1;
    std::vector<MaterialLayer> layers;
};

struct LayeredResult {
    bool ok = false;
    std::string error;
    Image albedo, metalRough, normal, ao;
    std::vector<float> coverage;  ///< per layer: the share of the model's texels it covers (mask x strength, mean)
    int texelsUsed = 0;
};

/// Bake `mat` into pictures of `opt.size` for `low` (needs a picture wrap), with `high` (or null) as the surface.
LayeredResult BakeLayeredMaterial(const Mesh& low, const Mesh* high, const LayeredMaterial& mat, const BakeOptions& opt = BakeOptions());

/// The named presets, in a fixed order.
const std::vector<LayeredMaterial>& MaterialPresets();
/// The preset called `name`, or null.
const LayeredMaterial* FindMaterialPreset(const std::string& name);

} // namespace okay::modeling
