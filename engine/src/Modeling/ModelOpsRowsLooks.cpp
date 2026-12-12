// ModelOpsRowsLooks.cpp: picture wrap (UVs), packing, slots and face colours.
// Rows of the one ModelOps table (ModelOps.hpp); ModelOps.cpp gathers them in order (ModelOpsRows.hpp).
#include "ModelOpsRows.hpp"

namespace okay::modeling::oprows {

void AddLookRows(std::vector<ModelOpDef>& t) {
    // ---- Looks ----
    t.push_back(Row("project_wrap", "Wrap a picture simply", "Lay a picture over the model from outside (replaces the model's picture wrap, its UVs).", N::Nothing,
        {Pick(U::Choice, "shape", "From", "Box: from six sides. Flat: straight along one direction. Tube and Ball: wrapped around.", {"box", "flat", "tube", "ball"}, 0),
         Axis("Flat only: the direction the picture is laid along.", 1),
         Val(U::Factor, "tile", "Repeats", "How many times the picture repeats across the model.", 0.01, 1000, 1)},
        [](Mesh& m, const ModelOpCall& c, std::string&) {
            switch (c.Int("shape")) {
                case 1:  m.ProjectUVPlanar(c.Int("axis"), c.F("tile")); break;
                case 2:  m.ProjectUVCylinder(c.F("tile")); break;
                case 3:  m.ProjectUVSphere(c.F("tile")); break;
                default: m.ProjectUVBox(c.F("tile")); break;
            }
            return true;
        }));
    t.push_back(Uses(Row("unwrap", "Unwrap for a picture", "Flatten the surface into pieces a picture can be painted on (replaces the picture wrap, its UVs). Picked faces only, or the whole model.", N::Nothing,
        {Val(U::Fraction, "margin", "Gap", "The gap between the flattened pieces, as a share of the picture.", 0, 0.2, 0.02),
         Pick(U::Choice, "seams", "Cuts", "By place: also cut between parts and material slots and along edges sharper than 60 degrees or creased, and lay the cuts the unwrapper adds on the hidden sides (under, behind). Marked only: cut only where seams are marked (and where a part must be opened).", {"by place", "marked only"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            std::vector<int> triFace;
            PolyMesh pm = AsPoly(m, &triFace);
            std::set<int> polys;
            for (int f : c.picked.faces) if ((std::size_t)f < triFace.size() && triFace[(std::size_t)f] < (int)pm.faces.size()) polys.insert(triFace[(std::size_t)f]);
            const std::vector<int> faces(polys.begin(), polys.end());
            UnwrapOptions opt;
            opt.margin = c.F("margin");
            const bool byPlace = c.Int("seams") == 0;
            opt.hiddenCuts = byPlace;
            SeamReport seams;
            if (byPlace) seams = MarkSeamsByPlace(pm, SeamOptions(), faces);
            UnwrapReport rep;
            if (!Unwrap(pm, faces, opt, &rep)) { msg = "There was nothing to flatten."; return false; }
            ReplaceWithPoly(m, pm);
            msg = "Flattened into " + std::to_string(rep.islands) + " pieces" + (seams.Total() ? " (" + std::to_string(seams.Total()) + " cuts added by place)" : std::string()) + ".";
            return true;
        }), N::Faces));
    t.push_back(Row("pack_uvs", "Pack picture pieces", "Lay the model's flattened pieces (UV islands) side by side in the picture square without overlapping. With even detail, every piece is first sized to its real surface area, so the picture is equally sharp everywhere.", N::Nothing,
        {Val(U::Fraction, "margin", "Gap", "The gap between pieces, as a share of the picture.", 0, 0.2, 0.02),
         Pick(U::Choice, "even", "Even detail", "on: size the pieces by their surface area first.", {"on", "off"}, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string& msg) {
            PolyMesh pm = AsPoly(m);
            const bool hadWrap = m.HasUVs() || m.HasCornerUVs();
            if (!hadWrap) {   // nothing to pack yet: flatten first, then pack as asked
                UnwrapOptions opt;
                opt.pack = false;
                MarkSeamsByPlace(pm);   // cut between parts and at the hard edges first, so a box opens into flat sides, not one bent piece
                if (!Unwrap(pm, {}, opt)) { msg = "There was nothing to flatten."; return false; }
            }
            PackUVIslands(pm, {}, c.F("margin"), c.Int("even") == 0);
            const std::size_t pieces = UVIslands(pm).size();
            ReplaceWithPoly(m, pm);
            msg = (hadWrap ? "Packed " : "The model had no picture wrap, so it was unwrapped first (cut between parts and at edges sharper than 60 degrees). Packed ") + std::to_string(pieces) + " pieces.";
            return true;
        }));
    t.push_back(Row("assign_slot", "Put faces in a slot", "Give the picked faces to a material slot, so they take that slot's colour.", N::Faces,
        {Val(U::Count, "slot", "Slot", "The slot number, starting at 0.", 0, 255, 0)},
        [](Mesh& m, const ModelOpCall& c, std::string&) { m.AssignSlot(c.picked.faces, c.Int("slot")); return true; }));
    t.push_back(Uses(Row("face_colour", "Colour faces", "Paint the picked faces, or the whole model when nothing is picked, in one colour.", N::Nothing,
        {Val(U::Fraction, "red", "Red", "0 to 1.", 0, 1, 0.8), Val(U::Fraction, "green", "Green", "0 to 1.", 0, 1, 0.3), Val(U::Fraction, "blue", "Blue", "0 to 1.", 0, 1, 0.3)},
        [](Mesh& m, const ModelOpCall& c, std::string&) {
            const Color col{c.F("red"), c.F("green"), c.F("blue"), 1.0f};
            if (!c.picked.faces.empty()) { m.FillFacesColor(c.picked.faces, col); return true; }
            m.triColors.assign((std::size_t)m.TriangleCount(), col);
            return true;
        }, {"paint.all", "paint.faces"}), N::Faces));
}

} // namespace okay::modeling::oprows
