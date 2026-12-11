// MaterialLayers.cpp: layered materials baked into a model's pictures (see MaterialLayers.hpp for the method).
#include "okay/Modeling/MaterialLayers.hpp"
#include "okay/Math/Noise.hpp"
#include "okay/Render/ProcTexture.hpp"
#include <algorithm>
#include <cmath>

namespace okay::modeling {

float MaskRamp::At(float x) const {
    if (!on) return 1.0f;
    if (std::fabs(to - from) < 1e-6f) return x >= from ? 1.0f : 0.0f;
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

namespace {

bool PartMatches(const std::vector<std::string>& wanted, const std::vector<std::string>& names, int part) {
    if (wanted.empty()) return true;
    if (part < 0 || part >= (int)names.size()) return false;
    const std::string& n = names[(std::size_t)part];
    for (const std::string& w : wanted)
        if (n == w || (n.size() > w.size() && n.compare(0, w.size(), w) == 0 && n[w.size()] == '/')) return true;
    return false;
}

Color Mix(const Color& a, const Color& b, float t) {
    return Color{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f};
}

// A picture read at (u, v) repeating, nearest texel with a bilinear blend.
Color Sample(const Image& img, float u, float v) {
    const int w = img.Width(), h = img.Height();
    if (w <= 0 || h <= 0) return Color{1, 1, 1, 1};
    const float x = (u - std::floor(u)) * w - 0.5f, y = (1.0f - (v - std::floor(v))) * h - 0.5f;
    const int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
    const float fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy) { return img.GetPixel(((xx % w) + w) % w, ((yy % h) + h) % h); };
    return Mix(Mix(at(x0, y0), at(x0 + 1, y0), fx), Mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy);
}

float PartHash(int part, std::uint32_t seed) {
    std::uint32_t h = (std::uint32_t)(part + 1) * 2654435761u ^ seed * 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u; h ^= h >> 16;
    return (float)(h & 0xFFFF) / 32767.5f - 1.0f;
}

} // namespace

LayeredResult BakeLayeredMaterial(const Mesh& low, const Mesh* high, const LayeredMaterial& mat, const BakeOptions& optIn) {
    LayeredResult r;
    BakeOptions opt = optIn;
    opt.size = std::clamp(opt.size, 16, 2048);
    bool wantThin = false;
    for (const MaterialLayer& l : mat.layers) wantThin = wantThin || l.mask.thin.on;
    const unsigned what = BakeAO | BakeCurvature | (high ? BakeNormal : 0u) | (wantThin ? BakeThickness : 0u);
    BakeTexels tx;
    const BakeResult bake = BakeTextures(low, high, what, opt, &tx);
    if (!bake.ok) { r.error = bake.error; return r; }
    r.texelsUsed = bake.texelsUsed;
    const int S = tx.size;
    const std::size_t n = (std::size_t)S * S;
    const Mesh& surface = high && !high->triangles.empty() ? *high : low;
    const std::vector<std::string>& names = !surface.partNames.empty() ? surface.partNames : low.partNames;
    Vec3 lo, hi;
    surface.Bounds(lo, hi);
    const float size = std::max(1e-6f, std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)));
    const float tall = std::max(1e-6f, hi.y - lo.y);
    const NoiseField field(mat.seed);
    // Smooth blotches 0..1 (fractal gradient noise) and cells (cellular noise) laid in space.
    auto fractal = [&](float x, float y, float z, int octaves) {
        FractalParams fp;
        fp.octaves = octaves;
        return std::clamp(0.5f + 0.7f * field.Fbm3(NoiseType::Perlin, x, y, z, fp), 0.0f, 1.0f);
    };
    const Image texture = mat.texture.empty() ? Image() : GenerateProcTexture(mat.texture);

    std::vector<Color> albedo(n, mat.base);
    std::vector<float> rough(n, mat.roughness), metal(n, mat.metallic), height(n, 0.0f);
    std::vector<double> cover(mat.layers.size(), 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        if (!tx.used[i]) continue;
        const Vec3 p = tx.position[i];
        const Vec3 q = (p - lo) * (1.0f / size);   // the place in model sizes: noise scales with the model
        const float u = ((float)(i % (std::size_t)S) + 0.5f) / S, v = 1.0f - ((float)(i / (std::size_t)S) + 0.5f) / S;
        Color c = mat.base;
        if (mat.faceColours && low.HasFaceColors() && tx.lowTri[i] >= 0) c = low.triColors[(std::size_t)tx.lowTri[i]];
        if (texture.Valid()) {
            const Color t = Sample(texture, u * mat.tile, v * mat.tile);
            c = Color{c.r * t.r, c.g * t.g, c.b * t.b, 1.0f};
        }
        float wander = 0;
        if (mat.variation > 0) wander += mat.variation * (fractal(q.x * mat.variationScale, q.y * mat.variationScale, q.z * mat.variationScale, 4) - 0.5f) * 0.8f;
        if (mat.partVariation > 0) wander += mat.partVariation * 0.25f * PartHash(tx.part[i], mat.seed);
        if (wander != 0) c = Color{std::clamp(c.r * (1 + wander), 0.0f, 1.0f), std::clamp(c.g * (1 + wander), 0.0f, 1.0f), std::clamp(c.b * (1 + wander), 0.0f, 1.0f), 1.0f};
        float h = 0;
        if (mat.grain > 0) {
            const float gs = mat.grainScale;
            if (mat.cellGrain) { const WorleyResult w = field.Worley3(q.x * gs, q.y * gs, q.z * gs); h += mat.grain * std::clamp(w.f2 - w.f1, 0.0f, 1.0f); }
            else h += mat.grain * fractal(q.x * gs, q.y * gs, q.z * gs, 3);
        }
        float rr = mat.roughness, mm = mat.metallic;
        const float curv = tx.curvature[i], ao = tx.ao[i];
        const float convex = std::max(0.0f, curv), cavity = std::clamp(std::max(1.0f - ao, -curv), 0.0f, 1.0f);
        const float place = std::clamp((p.y - lo.y) / tall, 0.0f, 1.0f);
        const Vec3 f = tx.facing[i];
        for (std::size_t li = 0; li < mat.layers.size(); ++li) {
            const MaterialLayer& L = mat.layers[li];
            const LayerMask& M = L.mask;
            if (!PartMatches(M.parts, names, tx.part[i])) continue;
            float m = M.convex.At(convex) * M.cavity.At(cavity) * M.height.At(place) * M.thin.At(1.0f - tx.thickness[i]);
            if (M.facing.on) {
                const float len = M.facingDir.Magnitude();
                m *= M.facing.At(len > 0 ? Vec3::Dot(f, M.facingDir * (1.0f / len)) : 0.0f);
            }
            if (M.noise.on && m > 0) {
                const float s = M.noise.scale;
                float nv;
                if (M.noise.cellular) nv = std::clamp(field.Worley3(q.x * s + 31.0f * (float)li, q.y * s, q.z * s).f1, 0.0f, 1.0f);
                else nv = fractal(q.x * s + 13.0f * (float)li, q.y * s, q.z * s, M.noise.octaves);
                m *= M.noise.ramp.At(nv);
            }
            if (M.invert) m = 1.0f - m;
            const float a = std::clamp(m * L.strength, 0.0f, 1.0f);
            if (a <= 0) continue;
            c = Mix(c, L.colour, a);
            rr += (L.roughness - rr) * a;
            mm += (L.metallic - mm) * a;
            h += L.bump * a;
            cover[li] += a;
        }
        albedo[i] = Color{c.r, c.g, c.b, 1.0f - std::clamp(mat.clear, 0.0f, 1.0f)};
        rough[i] = std::clamp(rr, 0.0f, 1.0f);
        metal[i] = std::clamp(mm, 0.0f, 1.0f);
        height[i] = h;
    }
    for (double& c : cover) r.coverage.push_back(r.texelsUsed ? (float)(c / r.texelsUsed) : 0.0f);

    // Pictures: every used texel, then grown outward so filtering at the cuts does not pull in the background.
    auto make = [&](Image& img, auto colourOf, const Color& background) {
        img = Image(S, S);
        img.Fill(background);
        for (std::size_t i = 0; i < n; ++i) if (tx.used[i]) img.SetPixel((int)(i % (std::size_t)S), (int)(i / (std::size_t)S), colourOf(i));
        std::vector<char> filled = tx.used;
        DilateTexels(img, filled, std::clamp(opt.dilate, 0, 32));
    };
    make(r.albedo, [&](std::size_t i) { return albedo[i]; }, mat.base);
    // glTF's packed form: red ambient occlusion, green roughness, blue metal.
    make(r.metalRough, [&](std::size_t i) { return Color{tx.ao[i], rough[i], metal[i], 1.0f}; }, Color{1, mat.roughness, mat.metallic, 1});
    make(r.ao, [&](std::size_t i) { const float g = tx.ao[i]; return Color{g, g, g, 1.0f}; }, Color{1, 1, 1, 1});
    // Normal: the detailed model's (when there is one) tilted by the slope of the layers' height.
    const float k = (float)S * 0.05f;
    auto hAt = [&](int x, int y, std::size_t self) {
        if (x < 0 || y < 0 || x >= S || y >= S) return height[self];
        const std::size_t j = (std::size_t)y * S + x;
        return tx.used[j] ? height[j] : height[self];
    };
    make(r.normal, [&](std::size_t i) {
        Vec3 nb{0, 0, 1};
        if (bake.normal.Valid()) { const Color c = bake.normal.GetPixel((int)(i % (std::size_t)S), (int)(i / (std::size_t)S)); nb = Vec3{c.r * 2 - 1, c.g * 2 - 1, c.b * 2 - 1}; }
        const int x = (int)(i % (std::size_t)S), y = (int)(i / (std::size_t)S);
        const float dhdu = (hAt(x + 1, y, i) - hAt(x - 1, y, i)) * 0.5f;
        const float dhdv = -(hAt(x, y + 1, i) - hAt(x, y - 1, i)) * 0.5f;   // rows run down the picture, v runs up
        Vec3 t{nb.x - k * dhdu, nb.y - k * dhdv, nb.z};
        const float l = t.Magnitude();
        t = l > 1e-12f ? t * (1.0f / l) : Vec3{0, 0, 1};
        return Color{t.x * 0.5f + 0.5f, t.y * 0.5f + 0.5f, t.z * 0.5f + 0.5f, 1.0f};
    }, Color{0.5f, 0.5f, 1.0f, 1.0f});
    r.ok = true;
    return r;
}

// ---- Presets: plain data, tuned by eye on the benchmark models (our own numbers) ----
namespace {

MaskRamp Ramp(float from, float to) { return MaskRamp{true, from, to}; }
MaskNoise Blotches(float scale, float from, float to, bool cellular = false) { MaskNoise n; n.on = true; n.scale = scale; n.cellular = cellular; n.ramp = Ramp(from, to); return n; }

MaterialLayer Layer(const char* name, Color c, float rough, float metal, float strength, float bump) {
    MaterialLayer l;
    l.name = name; l.colour = c; l.roughness = rough; l.metallic = metal; l.strength = strength; l.bump = bump;
    return l;
}

std::vector<LayeredMaterial> MakePresets() {
    std::vector<LayeredMaterial> out;
    {   // Painted metal: paint worn to bare metal on the edges, rust where water stands, dirt in the hollows.
        LayeredMaterial m;
        m.name = "painted_metal"; m.base = Color{0.18f, 0.32f, 0.52f, 1}; m.roughness = 0.45f; m.metallic = 0.0f;
        m.variation = 0.15f; m.variationScale = 4.0f; m.partVariation = 0.2f; m.seed = 11;
        MaterialLayer wear = Layer("edge_wear", Color{0.62f, 0.62f, 0.64f, 1}, 0.3f, 1.0f, 1.0f, -0.05f);
        wear.mask.convex = Ramp(0.25f, 0.6f); wear.mask.noise = Blotches(9.0f, 0.35f, 0.6f);
        MaterialLayer rust = Layer("rust", Color{0.45f, 0.2f, 0.08f, 1}, 0.9f, 0.0f, 0.85f, 0.08f);
        rust.mask.cavity = Ramp(0.25f, 0.6f); rust.mask.noise = Blotches(6.0f, 0.5f, 0.7f);
        MaterialLayer dirt = Layer("grime", Color{0.16f, 0.14f, 0.11f, 1}, 0.95f, 0.0f, 0.7f, 0.0f);
        dirt.mask.cavity = Ramp(0.35f, 0.8f);
        m.layers = {wear, rust, dirt};
        out.push_back(m);
    }
    {   // Worn wood: grain from the wood picture, lighter where hands rub the edges, darker in the joints.
        LayeredMaterial m;
        m.name = "worn_wood"; m.base = Color{0.95f, 0.9f, 0.85f, 1}; m.roughness = 0.7f; m.texture = "proc:wood"; m.tile = 2.0f;
        m.variation = 0.2f; m.variationScale = 3.0f; m.partVariation = 0.35f; m.grain = 0.15f; m.grainScale = 30.0f; m.seed = 23;
        MaterialLayer rub = Layer("rubbed_edges", Color{0.72f, 0.55f, 0.36f, 1}, 0.5f, 0.0f, 0.8f, -0.03f);
        rub.mask.convex = Ramp(0.2f, 0.55f); rub.mask.noise = Blotches(7.0f, 0.3f, 0.55f);
        MaterialLayer dirt = Layer("dirt", Color{0.2f, 0.15f, 0.1f, 1}, 0.9f, 0.0f, 0.75f, 0.0f);
        dirt.mask.cavity = Ramp(0.3f, 0.75f);
        m.layers = {rub, dirt};
        out.push_back(m);
    }
    {   // Stone: cells of different greys, moss on what faces up low down, dark in the joints.
        LayeredMaterial m;
        m.name = "stone"; m.base = Color{0.55f, 0.53f, 0.5f, 1}; m.roughness = 0.85f;
        m.variation = 0.3f; m.variationScale = 5.0f; m.grain = 0.22f; m.grainScale = 12.0f; m.cellGrain = true; m.seed = 37;
        MaterialLayer moss = Layer("moss", Color{0.22f, 0.33f, 0.12f, 1}, 0.95f, 0.0f, 0.9f, 0.1f);
        moss.mask.facing = Ramp(0.35f, 0.8f); moss.mask.height = Ramp(0.7f, 0.2f); moss.mask.noise = Blotches(5.0f, 0.45f, 0.65f);
        MaterialLayer dirt = Layer("dirt", Color{0.2f, 0.19f, 0.17f, 1}, 0.95f, 0.0f, 0.8f, 0.0f);
        dirt.mask.cavity = Ramp(0.3f, 0.7f);
        MaterialLayer chips = Layer("chipped_edges", Color{0.72f, 0.7f, 0.66f, 1}, 0.8f, 0.0f, 0.7f, -0.05f);
        chips.mask.convex = Ramp(0.3f, 0.7f); chips.mask.noise = Blotches(14.0f, 0.4f, 0.6f, true);
        m.layers = {moss, dirt, chips};
        out.push_back(m);
    }
    {   // Leather: pebbled grain, lighter and shinier where it is rubbed, dark in the creases.
        LayeredMaterial m;
        m.name = "leather"; m.base = Color{0.3f, 0.16f, 0.08f, 1}; m.roughness = 0.6f;
        m.variation = 0.15f; m.variationScale = 6.0f; m.grain = 0.12f; m.grainScale = 60.0f; m.cellGrain = true; m.seed = 41;
        MaterialLayer rub = Layer("rubbed", Color{0.5f, 0.32f, 0.18f, 1}, 0.4f, 0.0f, 0.75f, 0.0f);
        rub.mask.convex = Ramp(0.15f, 0.5f);
        MaterialLayer crease = Layer("creases", Color{0.12f, 0.06f, 0.03f, 1}, 0.75f, 0.0f, 0.7f, -0.05f);
        crease.mask.cavity = Ramp(0.3f, 0.7f);
        m.layers = {rub, crease};
        out.push_back(m);
    }
    {   // Cloth: soft and matt, fine weave bump, dust on what faces up.
        LayeredMaterial m;
        m.name = "cloth"; m.base = Color{0.35f, 0.4f, 0.5f, 1}; m.roughness = 0.92f;
        m.variation = 0.1f; m.variationScale = 8.0f; m.grain = 0.2f; m.grainScale = 120.0f; m.seed = 53;
        MaterialLayer dust = Layer("dust", Color{0.6f, 0.58f, 0.52f, 1}, 0.98f, 0.0f, 0.35f, 0.0f);
        dust.mask.facing = Ramp(0.5f, 0.95f); dust.mask.noise = Blotches(10.0f, 0.4f, 0.7f);
        MaterialLayer fold = Layer("folds", Color{0.18f, 0.2f, 0.26f, 1}, 0.95f, 0.0f, 0.5f, 0.0f);
        fold.mask.cavity = Ramp(0.3f, 0.7f);
        m.layers = {dust, fold};
        out.push_back(m);
    }
    {   // Plastic: one smooth colour, a little dirt in the hollows, faint scuffs on the edges.
        LayeredMaterial m;
        m.name = "plastic"; m.base = Color{0.8f, 0.15f, 0.12f, 1}; m.roughness = 0.35f; m.variation = 0.04f; m.seed = 67;
        MaterialLayer scuff = Layer("scuffs", Color{0.9f, 0.4f, 0.38f, 1}, 0.6f, 0.0f, 0.4f, 0.0f);
        scuff.mask.convex = Ramp(0.4f, 0.8f); scuff.mask.noise = Blotches(16.0f, 0.5f, 0.7f);
        MaterialLayer dirt = Layer("dirt", Color{0.2f, 0.18f, 0.16f, 1}, 0.8f, 0.0f, 0.4f, 0.0f);
        dirt.mask.cavity = Ramp(0.4f, 0.85f);
        m.layers = {scuff, dirt};
        out.push_back(m);
    }
    {   // Rubber: dark, matt, grey dust on top and worn shiny on the edges.
        LayeredMaterial m;
        m.name = "rubber"; m.base = Color{0.07f, 0.07f, 0.075f, 1}; m.roughness = 0.88f; m.grain = 0.1f; m.grainScale = 80.0f; m.seed = 71;
        MaterialLayer dust = Layer("dust", Color{0.35f, 0.33f, 0.3f, 1}, 0.95f, 0.0f, 0.4f, 0.0f);
        dust.mask.facing = Ramp(0.4f, 0.9f); dust.mask.noise = Blotches(8.0f, 0.4f, 0.7f);
        MaterialLayer worn = Layer("worn", Color{0.12f, 0.12f, 0.12f, 1}, 0.55f, 0.0f, 0.7f, 0.0f);
        worn.mask.convex = Ramp(0.3f, 0.7f);
        m.layers = {dust, worn};
        out.push_back(m);
    }
    {   // Glass-like: clear and smooth, a little grime in the corners.
        LayeredMaterial m;
        m.name = "glass_like"; m.base = Color{0.85f, 0.92f, 0.95f, 1}; m.roughness = 0.05f; m.clear = 0.85f; m.seed = 79;
        MaterialLayer grime = Layer("grime", Color{0.45f, 0.45f, 0.4f, 1}, 0.6f, 0.0f, 0.5f, 0.0f);
        grime.mask.cavity = Ramp(0.35f, 0.8f);
        m.layers = {grime};
        out.push_back(m);
    }
    return out;
}

} // namespace

const std::vector<LayeredMaterial>& MaterialPresets() {
    static const std::vector<LayeredMaterial> presets = MakePresets();
    return presets;
}

const LayeredMaterial* FindMaterialPreset(const std::string& name) {
    for (const LayeredMaterial& m : MaterialPresets()) if (m.name == name) return &m;
    return nullptr;
}

} // namespace okay::modeling
