#pragma once
// Looking at one model from fixed sides without a scene or a camera: what an agent (or a test) uses to see the shape it
// made, and to compare it with a reference picture by numbers.
//
//   ViewModel          one side (front, back, left, right, top, bottom, or a corner view) drawn flat (orthographic)
//                      into a small grid: which cells the model covers, how near each covered cell is, and a shaded
//                      colour from the model's face colours (a light from over the viewer's shoulder)
//   ViewText           the covered cells as rows of characters (darker = farther), short enough for an agent to read
//   SilhouetteFromImage  a reference picture as a covered / not covered grid (alpha, else difference from the corner colour)
//   CompareSilhouettes how well two outlines agree after each is fitted into its own bounds: the overlap over the union
//                      (intersection over union, 1 = the same outline), and the aspect ratio of each
//
// The scene's renderer (Render/SoftwareRenderer.hpp) draws whole scenes through a camera with lights and materials;
// this draws one mesh flat for measuring, so the two are not the same job. Written from the plain method: each
// triangle is projected onto the view plane and its covered cell centres are found with edge functions (the signs of
// three 2D cross products), keeping the nearest depth per cell. Our own code.
//
// The picture look (ViewLook, what model.views saves as PNG): what a game shows of the model rather than its bare
// faces. Smooth facings per corner (the model's own normals when it has them; else the faces around a point that meet
// at less than an angle share one facing, and creased edges always stay sharp), the Mesh Renderer's normal map in
// tangent space (the frame of each triangle from its picture wrap, made square to the facing: the same frame
// Modeling/Bake writes it in, so a baked map reads back as the detail it came from), its ambient occlusion map and
// colour picture, and three lights (a key light from above and to the left with a soft highlight, a dim fill from the
// right, a rim light from behind that outlines the shape), with several samples per cell so edges are smooth. Written
// from the general three-point lighting setup of photography and the usual Lambert (diffuse) and Blinn (highlight)
// shading terms, in linear light with a 2.2 gamma at the end.
#include "okay/Graphics/Image.hpp"
#include "okay/Render/Mesh.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace okay::modeling {

/// The sides a model can be looked at from. "front" looks at the +Z side (the way a model faces), "right" at +X, "top" at +Y.
enum class ViewSide { Front, Back, Right, Left, Top, Bottom, Corner };
const char* ViewSideName(ViewSide s);
/// "front", "back", "right", "left", "top", "bottom", "corner" (any case). False for another word.
bool ViewSideFromName(const std::string& name, ViewSide& out);

struct ModelView {
    ViewSide side = ViewSide::Front;
    int width = 0, height = 0;
    std::vector<std::uint8_t> covered;   ///< width * height, row 0 at the top, 1 = the model is there
    std::vector<float> depth;            ///< 0 (nearest point of the model) to 1 (farthest), covered cells only
    std::vector<Color> colour;           ///< shaded colour per cell (background where not covered)
    float worldWidth = 0, worldHeight = 0;   ///< the model's size across and up in this view, in units
    float cell = 0;                      ///< units per cell
    int coveredCells = 0;
    float Coverage() const { return width * height > 0 ? (float)coveredCells / (float)(width * height) : 0.0f; }
    /// As a picture (RGBA), each cell `scale` x `scale` pixels.
    Image ToImage(int scale = 1) const;
};

/// How ViewModel shades. The default is the plain look used for measuring (each face flat, one light).
struct ViewLook {
    bool shaded = false;               ///< true: the picture look below; false: the plain flat look
    float smoothAngle = 60.0f;         ///< (no normals of its own) faces meeting at less than this many degrees share a facing; 0 = flat
    const Image* normalMap = nullptr;  ///< tangent-space normal map (as Modeling/Bake writes it), read through the picture wrap
    float normalStrength = 1.0f;       ///< 0 = ignore the map, 1 = as baked
    const Image* aoMap = nullptr;      ///< ambient occlusion picture (white = open), darkens the ambient and fill light
    const Image* colourMap = nullptr;  ///< colour picture, multiplied with the face colour
    int samples = 3;                   ///< samples per cell each way (1 to 4): smooth edges
    /// The picture look with these maps (any may be null).
    static ViewLook Picture(const Image* normalMap = nullptr, const Image* aoMap = nullptr, const Image* colourMap = nullptr) {
        ViewLook l; l.shaded = true; l.normalMap = normalMap; l.aoMap = aoMap; l.colourMap = colourMap; return l;
    }
};

/// Draw `mesh` from `side` into a grid of at most `cells` across the longer side (8 to 1024). The model is fitted into
/// the grid with a one-cell border, keeping its proportions. An empty or broken mesh gives a view with no cells covered.
ModelView ViewModel(const Mesh& mesh, ViewSide side, int cells = 48);
/// The same with a look (ViewLook::Picture() for what a game shows). Coverage and depth are the same as the plain view's.
ModelView ViewModel(const Mesh& mesh, ViewSide side, int cells, const ViewLook& look);
/// Per-corner facings (3 per triangle) for shading: the mesh's own normals when it has them, else faces around a point
/// meeting at less than `angleDegrees` share one (area-weighted) facing, and creased edges (Mesh::creases) stay sharp.
std::vector<Vec3> CornerFacings(const Mesh& mesh, float angleDegrees);

/// The covered cells as text: one line per row, ' ' for empty and ".:-=+*#%@" from far to near.
std::string ViewText(const ModelView& view);

/// A reference picture as a covered grid (only `covered`, `width`, `height` and `coveredCells` are set). When the
/// picture has see-through pixels, a pixel is covered when its alpha is at least 0.5; when it has none, when its colour
/// differs from the top-left corner's (taken as the background) by more than `threshold` (0..1, the largest channel
/// difference).
ModelView SilhouetteFromImage(const Image& img, float threshold = 0.25f);
/// The same from rows of text: any character other than ' ' and '.' is covered. All rows are padded to the longest.
ModelView SilhouetteFromText(const std::vector<std::string>& rows);

struct SilhouetteMatch {
    float overlap = 0;          ///< intersection over union after fitting each outline into its own bounds, 0..1
    float aspectModel = 0;      ///< width / height of the model's outline
    float aspectReference = 0;  ///< width / height of the reference's outline
    bool ok = false;            ///< false when either outline covers nothing
};
/// Compare two outlines (from ViewModel, SilhouetteFromImage or SilhouetteFromText). Each is cropped to its bounds and
/// resampled to a common `cells` x `cells` grid before counting, so size and placement in the picture do not matter;
/// the aspect ratios are reported separately so a stretched copy is still caught.
SilhouetteMatch CompareSilhouettes(const ModelView& model, const ModelView& reference, int cells = 64);
/// The two outlines as CompareSilhouettes sees them (each cropped to its bounds and fitted to `cells` x `cells`), drawn
/// over each other as a picture of `scale` pixels per cell: grey where both cover, red where only the model does, blue
/// where only the reference does, white where neither.
Image OutlineOverlay(const ModelView& model, const ModelView& reference, int cells = 64, int scale = 4);

} // namespace okay::modeling
